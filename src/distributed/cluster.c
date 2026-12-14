#include "cluster.h"
#include "consistent_hash.h"
#include "network.h"
#include "wal.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
typedef struct{uint64_t last,ack;} peer;
struct db_cluster{
    cluster_config config;lsm_tree*storage;hash_ring*ring;
    pthread_mutex_t lock;pthread_t thread;atomic_bool stop;peer peers[CLUSTER_MAX_NODES];
    uint64_t last_contact,leader_seq;int started;
};
static uint64_t now_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;}
static int member(const cluster_config*c,unsigned id){for(unsigned i=0;i<c->member_count;i++)if(c->members[i]==id)return (int)i;return -1;}
int cluster_validate(const cluster_config*c){
    if(c->role==ROLE_STANDALONE)return 0;
    if(c->role>ROLE_FOLLOWER||!c->id[0]||!c->node_id||!c->leader_id||!c->member_count||c->member_count>CLUSTER_MAX_NODES||member(c,c->node_id)<0||member(c,c->leader_id)<0)return -1;
    if((c->role==ROLE_LEADER)!=(c->node_id==c->leader_id))return -1;
    for(unsigned i=0;i<c->member_count;i++){if(!c->members[i])return -1;for(unsigned j=0;j<i;j++)if(c->members[i]==c->members[j])return -1;}
    struct in_addr a;if(c->role==ROLE_FOLLOWER&&(!c->leader_port||inet_pton(AF_INET,c->leader_host,&a)!=1))return -1;
    return 0;
}
static int dial(const cluster_config*c){
    struct sockaddr_in sa={.sin_family=AF_INET,.sin_port=htons((uint16_t)c->leader_port)};
#ifdef __APPLE__
    sa.sin_len=sizeof(sa);
#endif
    if(inet_pton(AF_INET,c->leader_host,&sa.sin_addr)!=1)return -1;
    int fd=tcp_socket(1);if(fd<0)return -1;
    int rc=connect(fd,(struct sockaddr*)&sa,sizeof(sa));if(rc&&errno!=EINPROGRESS)goto bad;
    if(rc){struct pollfd p={fd,POLLOUT,0};if(poll(&p,1,500)<=0)goto bad;int error=0;socklen_t size=sizeof(error);if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&size)||error)goto bad;}
    int flags=fcntl(fd,F_GETFL);if(flags<0||fcntl(fd,F_SETFL,flags&~O_NONBLOCK)||tcp_nodelay(fd))goto bad;
    struct timeval timeout={.tv_usec=500000};if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout))||setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout)))goto bad;
    return fd;
bad:close(fd);return -1;
}
static int transfer(int fd,unsigned char*p,size_t n,int send_mode){
    while(n){ssize_t z=send_mode?send(fd,p,n,DB_SEND_FLAGS):recv(fd,p,n,0);if(z<0&&errno==EINTR)continue;if(z<=0)return -1;p+=z;n-=(size_t)z;}return 0;
}
static int pull(db_cluster*c,int fd){
    uint64_t seq,offset;if(lsm_history_position(c->storage,&seq,&offset))return -1;
    unsigned char req[DB_HEADER+64+20],h[DB_HEADER];size_t kn=strlen(c->config.id);
    db_encode(req,(db_header){REPL_FETCH,(uint32_t)kn,20});memcpy(req+DB_HEADER,c->config.id,kn);
    db_write_u32(req+DB_HEADER+kn,c->config.node_id);db_write_u64(req+DB_HEADER+kn+4,seq);db_write_u64(req+DB_HEADER+kn+12,offset);
    if(transfer(fd,req,DB_HEADER+kn+20,1)||transfer(fd,h,sizeof(h),0))return -1;
    db_header response;if(db_decode(h,&response,1)||response.code!=DB_OK||response.value_len<8||response.value_len>8+32+DB_KEY_MAX+DB_VALUE_MAX)return -1;
    unsigned char*body=malloc(response.value_len);if(!body)return -1;
    if(transfer(fd,body,response.value_len,0)){free(body);return -1;}
    uint64_t target=db_read_u64(body);int rc=0;
    if(target<seq)rc=-1;
    else if(response.value_len>8){
        unsigned op;db_record r;
        if(wal_decode(body+8,response.value_len-8,&op,&r)||r.seq!=seq+1||r.seq>target||lsm_apply_replication(c->storage,op,r)!=DB_OK)rc=-1;else rc=1;
    }else if(target!=seq)rc=-1;
    free(body);
    if(rc>=0){pthread_mutex_lock(&c->lock);c->last_contact=now_ms();c->leader_seq=target;pthread_mutex_unlock(&c->lock);}
    return rc;
}
static void*follow(void*arg){
    db_cluster*c=arg;int fd=-1;
    while(!atomic_load(&c->stop)){
        if(fd<0)fd=dial(&c->config);
        int rc=fd<0?-1:pull(c,fd);
        if(rc<0&&fd>=0){close(fd);fd=-1;}
        if(rc<=0){struct timespec delay={0,rc<0?200000000:100000000};nanosleep(&delay,NULL);}
    }
    if(fd>=0)close(fd);
    return NULL;
}
db_cluster*cluster_start(const cluster_config*config,lsm_tree*t){
    if(cluster_validate(config)||!t||config->role==ROLE_STANDALONE)return NULL;
    db_cluster*c=calloc(1,sizeof(*c));if(!c)return NULL;c->config=*config;c->storage=t;atomic_init(&c->stop,0);
    c->ring=ring_create(config->members,config->member_count,128);
    if(!c->ring||pthread_mutex_init(&c->lock,NULL)){ring_destroy(c->ring);free(c);return NULL;}
    if(config->role==ROLE_FOLLOWER){
        if(pthread_create(&c->thread,NULL,follow,c)){pthread_mutex_destroy(&c->lock);ring_destroy(c->ring);free(c);return NULL;}c->started=1;
    }
    return c;
}
void cluster_stop(db_cluster*c){if(!c)return;atomic_store(&c->stop,1);if(c->started)pthread_join(c->thread,NULL);pthread_mutex_destroy(&c->lock);ring_destroy(c->ring);free(c);}
int cluster_read_only(db_cluster*c){return c&&c->config.role==ROLE_FOLLOWER;}
db_status cluster_fetch(db_cluster*c,const unsigned char*k,size_t kn,const unsigned char*v,size_t vn,db_blob*out){
    if(!c||c->config.role!=ROLE_LEADER)return DB_UNSUPPORTED;
    if(vn!=20||kn!=strlen(c->config.id)||memcmp(k,c->config.id,kn))return DB_BAD_REQUEST;
    unsigned id=db_read_u32(v);int i=member(&c->config,id);if(i<0||id==c->config.leader_id)return DB_BAD_REQUEST;
    uint64_t seq=db_read_u64(v+4),off=db_read_u64(v+12);
    db_status status=lsm_history_fetch(c->storage,seq,off,out);
    if(status==DB_OK){pthread_mutex_lock(&c->lock);c->peers[i]=(peer){now_ms(),seq};pthread_mutex_unlock(&c->lock);}
    return status;
}
static const char*health(uint64_t stamp,uint64_t now){if(!stamp||now-stamp>3000)return "unreachable";if(now-stamp>1000)return "suspected";return "healthy";}
static db_status blob_text(db_blob*out,const char*buf){
    out->len=strlen(buf);out->data=malloc(out->len?out->len:1);if(!out->data){out->len=0;return DB_INTERNAL;}memcpy(out->data,buf,out->len);return DB_OK;
}
db_status cluster_status(db_cluster*c,db_blob*out){
    if(!c)return DB_UNSUPPORTED;
    uint64_t seq=0,off=0;if(lsm_history_position(c->storage,&seq,&off))return DB_INTERNAL;
    char buf[2048];size_t used=(size_t)snprintf(buf,sizeof(buf),"cluster=%s\nnode_id=%u\nrole=%s\nleader_id=%u\nseq=%llu\nhistory_bytes=%llu\n",c->config.id,c->config.node_id,c->config.role==ROLE_LEADER?"leader":"follower",c->config.leader_id,(unsigned long long)seq,(unsigned long long)off);
    pthread_mutex_lock(&c->lock);uint64_t now=now_ms();
    if(c->config.role==ROLE_LEADER){
        for(unsigned i=0;i<c->config.member_count;i++)if(c->config.members[i]!=c->config.node_id){
            uint64_t ack=c->peers[i].ack;int n=snprintf(buf+used,sizeof(buf)-used,"peer_%u=%s ack=%llu lag=%llu\n",c->config.members[i],health(c->peers[i].last,now),(unsigned long long)ack,(unsigned long long)(seq>=ack?seq-ack:0));if(n>0&&(size_t)n<sizeof(buf)-used)used+=(size_t)n;
        }
    }else snprintf(buf+used,sizeof(buf)-used,"leader_health=%s\nobserved_leader_seq=%llu\nlag=%llu\n",health(c->last_contact,now),(unsigned long long)c->leader_seq,(unsigned long long)(c->leader_seq>=seq?c->leader_seq-seq:0));
    pthread_mutex_unlock(&c->lock);return blob_text(out,buf);
}
db_status cluster_route(db_cluster*c,const void*k,size_t len,db_blob*out){
    if(!c)return DB_UNSUPPORTED;
    char buf[64];snprintf(buf,sizeof(buf),"%u",ring_owner(c->ring,k,len));return blob_text(out,buf);
}
