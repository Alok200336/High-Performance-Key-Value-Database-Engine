#include "commands.h"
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
    db_status s=DB_OK;char buf[512];db_table*t=c->table;
    switch(h.code){
    case PUT:s=db_put(t,k,h.key_len,v,h.value_len);break;
    case GET:s=db_get(t,k,h.key_len,out);break;
    case DELETE:s=db_delete(t,k,h.key_len);break;
    case SCAN:s=db_scan(t,k,h.key_len,v,h.value_len,out);break;
    case EXISTS:s=text(out,db_exists(t,k,h.key_len)?"1":"0");break;
    case COUNT:snprintf(buf,sizeof(buf),"%zu",db_count(t));s=text(out,buf);break;
    case FLUSH:db_flush(t);break;
    case PING:s=text(out,"PONG");break;
    case INFO:s=text(out,"engine=sharded-memory\nprotocol=1\ndurability=volatile\nreplication=disabled\n");break;
    case STATS:{
        pool_stats p=db_table_pool_stats(t);
        snprintf(buf,sizeof(buf),"requests=%" PRIuFAST64 "\nerrors=%" PRIuFAST64 "\nconnections=%" PRIuFAST64 "\nkeys=%zu\npool_live=%zu\npool_reserved=%zu\npool_peak=%zu\npool_allocations=%zu\npool_slot_bytes=%zu\npool_alignment_slack_bytes=%zu\npool_unused_slot_bytes=%zu\n",
            atomic_load(&c->requests),atomic_load(&c->errors),atomic_load(&c->connections),db_count(t),p.live,p.reserved,p.peak,p.allocations,p.stride,(p.stride-p.object_size)*p.live,(p.reserved-p.live)*p.stride);
        s=text(out,buf);break;}
    case SAVE:case REPLICATE:s=DB_UNSUPPORTED;break;
    default:s=DB_BAD_REQUEST;break;
    }
    if(s!=DB_OK&&s!=DB_NOT_FOUND)atomic_fetch_add(&c->errors,1);
    return s;
}
