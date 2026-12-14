#include "commands.h"
#include "db_platform.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static db_status text(db_blob*out,const char*s){
    out->len=strlen(s);out->data=malloc(out->len?out->len:1);
    if(!out->data){out->len=0;return DB_INTERNAL;}
    memcpy(out->data,s,out->len);return DB_OK;
}
db_status db_execute(db_context*c,db_header h,const unsigned char*k,const unsigned char*v,db_blob*out){
    *out=(db_blob){0};atomic_fetch_add(&c->requests,1);
    if(!db_validate_request(h)){atomic_fetch_add(&c->errors,1);return DB_BAD_REQUEST;}
    if(cluster_read_only(c->cluster)&&(h.code==PUT||h.code==DELETE||h.code==FLUSH)){atomic_fetch_add(&c->errors,1);return DB_READ_ONLY;}
    db_status s=DB_OK;char buf[512];db_table*t=c->table;lsm_tree*l=c->lsm;
    switch(h.code){
    case PUT:s=l?lsm_put(l,k,h.key_len,v,h.value_len):db_put(t,k,h.key_len,v,h.value_len);break;
    case GET:s=l?lsm_get(l,k,h.key_len,out):db_get(t,k,h.key_len,out);break;
    case DELETE:s=l?lsm_delete(l,k,h.key_len):db_delete(t,k,h.key_len);break;
    case SCAN:s=l?lsm_scan(l,k,h.key_len,v,h.value_len,out):db_scan(t,k,h.key_len,v,h.value_len,out);break;
    case EXISTS:{int exists=0;if(l)s=lsm_exists(l,k,h.key_len,&exists);else exists=db_exists(t,k,h.key_len);if(s==DB_OK)s=text(out,exists?"1":"0");break;}
    case COUNT:{size_t count=0;if(l)s=lsm_count(l,&count);else count=db_count(t);if(s==DB_OK){snprintf(buf,sizeof(buf),"%zu",count);s=text(out,buf);}break;}
    case FLUSH:if(l)s=lsm_clear(l);else db_flush(t);break;
    case PING:s=text(out,"PONG");break;
    case INFO:if(c->cluster){s=cluster_status(c->cluster,out);break;}s=text(out,l?(DB_LINUX_IO?"engine=lsm\nprotocol=1\ndurability=fdatasync-per-mutation\nreplication=disabled\n":"engine=lsm\nprotocol=1\ndurability=fsync-per-mutation\nreplication=disabled\n"):"engine=sharded-memory\nprotocol=1\ndurability=volatile\nreplication=disabled\n");break;
    case STATS:{
        if(l){lsm_stats x=lsm_get_stats(l);snprintf(buf,sizeof(buf),"requests=%" PRIuFAST64 "\nerrors=%" PRIuFAST64 "\nconnections=%" PRIuFAST64 "\nkeys=%zu\nactive_bytes=%zu\nimmutable_bytes=%zu\nseq=%" PRIu64 "\npersisted_seq=%" PRIu64 "\ncompactions=%" PRIu64 "\nfailed=%d\n",atomic_load(&c->requests),atomic_load(&c->errors),atomic_load(&c->connections),x.count,x.active_bytes,x.immutable_bytes,x.seq,x.persisted_seq,x.compactions,x.failed);s=text(out,buf);break;}
        pool_stats p=db_table_pool_stats(t);
        snprintf(buf,sizeof(buf),"requests=%" PRIuFAST64 "\nerrors=%" PRIuFAST64 "\nconnections=%" PRIuFAST64 "\nkeys=%zu\npool_live=%zu\npool_reserved=%zu\npool_peak=%zu\npool_allocations=%zu\npool_slot_bytes=%zu\npool_alignment_slack_bytes=%zu\npool_unused_slot_bytes=%zu\n",
            atomic_load(&c->requests),atomic_load(&c->errors),atomic_load(&c->connections),db_count(t),p.live,p.reserved,p.peak,p.allocations,p.stride,(p.stride-p.object_size)*p.live,(p.reserved-p.live)*p.stride);
        s=text(out,buf);break;}
    case SAVE:s=l?lsm_save(l):DB_UNSUPPORTED;break;
    case REPLICATE:s=cluster_status(c->cluster,out);break;
    case REPL_FETCH:s=cluster_fetch(c->cluster,k,h.key_len,v,h.value_len,out);break;
    case ROUTE:s=cluster_route(c->cluster,k,h.key_len,out);break;
    default:s=DB_BAD_REQUEST;break;
    }
    if(s!=DB_OK&&s!=DB_NOT_FOUND)atomic_fetch_add(&c->errors,1);
    return s;
}
