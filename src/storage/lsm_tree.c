#include "db_platform.h"
#include "lsm_tree.h"
#include "memtable.h"
#include "sstable.h"
#include "wal.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#define CURRENT "wal.log"
#define FROZEN "wal.frozen"
#define TABLE "level1.sst"
#define HISTORY "history.log"
#define IDENTITY "cluster.identity"
#define L0 "level0.tmp"
#define L1 "level1.tmp"
struct lsm_tree {
    pthread_mutex_t mutex;pthread_cond_t condition;pthread_t thread;
    memtable *active,*immutable;sstable *disk;
    int dir,wal,failed,stop,cluster,follower;
    uint64_t replay_seq;
    size_t limit,count;uint64_t seq,compactions;
};
static int remove_file(int dir,const char*name){return unlinkat(dir,name,0)&&errno!=ENOENT?-1:0;}
static int mkdir_durable(const char*path){
    if(mkdir(path,0700)){return errno==EEXIST?0:-1;}
    char*parent=strdup(path);if(!parent)return -1;
    size_t n=strlen(parent);while(n>1&&parent[n-1]=='/')parent[--n]=0;
    char*slash=strrchr(parent,'/');
    const char*dir=".";
    if(slash){if(slash==parent)slash[1]=0;else *slash=0;dir=parent;}
    int fd=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    int rc=fd<0?-1:fsync(fd);if(fd>=0)close(fd);free(parent);return rc;
}
static int mkdir_parent(const char*path){
    char*copy=strdup(path);if(!copy)return -1;
    for(char*p=copy+1;*p;p++)if(*p=='/'){*p=0;if(mkdir_durable(copy)){free(copy);return -1;}*p='/';}
    int rc=mkdir_durable(copy);free(copy);return rc;
}
static void fail(lsm_tree*t){t->failed=1;fprintf(stderr,"event=storage_failure seq=%llu\n",(unsigned long long)t->seq);pthread_cond_broadcast(&t->condition);}
static int replay(void*ctx,unsigned op,db_record r){
    lsm_tree*t=ctx;if(t->cluster&&r.seq!=++t->replay_seq)return -1;if(r.seq<=sstable_seq(t->disk))return 0;
    if(op==WAL_CLEAR){memtable_clear(t->active,r.seq);return 0;}
    return memtable_set(t->active,r);
}
/* L0 is a temporary immutable flush run. The complete L1 replacement is the
 * durable manifest: validated + fdatasynced before atomic rename and dir fsync.
 * Frozen WAL is retained until publication has succeeded. */
static int compact(lsm_tree*t,memtable*m,sstable*base,sstable**out){
    *out=NULL;sstable*l0=NULL,*l1=NULL;int rc=-1;
    if(sstable_write_l0(t->dir,L0,m)||sstable_open(t->dir,L0,&l0)||sstable_merge(t->dir,L1,base,l0)||sstable_open(t->dir,L1,&l1))goto done;
    if(renameat(t->dir,L1,t->dir,TABLE)||fsync(t->dir))goto done;
    *out=l1;l1=NULL;rc=0;
done:sstable_close(l0);sstable_close(l1);return rc;
}
static int freeze(lsm_tree*t){
    if(!memtable_seq(t->active)||memtable_seq(t->active)<=sstable_seq(t->disk))return 0;
    if(t->immutable)return -1;
    memtable*m=memtable_create();if(!m)return -1;
    if(!t->cluster){
        if(renameat(t->dir,CURRENT,t->dir,FROZEN)||fsync(t->dir)){memtable_destroy(m);return -1;}
        int next=wal_open_new(t->dir,CURRENT);if(next<0){memtable_destroy(m);return -1;}
        close(t->wal);t->wal=next;
    }
    t->immutable=t->active;t->active=m;
    pthread_cond_broadcast(&t->condition);return 0;
}
static void*background(void*arg){
    lsm_tree*t=arg;pthread_mutex_lock(&t->mutex);
    for(;;){
        while(!t->immutable&&!t->stop&&!t->failed)pthread_cond_wait(&t->condition,&t->mutex);
        if(t->failed||(!t->immutable&&t->stop))break;
        memtable*m=t->immutable;sstable*base=t->disk;pthread_mutex_unlock(&t->mutex);
        sstable*next=NULL;int rc=compact(t,m,base,&next);
        pthread_mutex_lock(&t->mutex);
        if(rc){fail(t);break;}
        t->disk=next;t->immutable=NULL;t->compactions++;
        sstable_close(base);memtable_destroy(m);
        if(remove_file(t->dir,FROZEN)||remove_file(t->dir,L0)||fsync(t->dir)){fail(t);break;}
        pthread_cond_broadcast(&t->condition);
    }
    pthread_mutex_unlock(&t->mutex);return NULL;
}
static int identity_check(int dir,const char*identity){
    int fd=openat(dir,IDENTITY,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(!identity){if(fd>=0){close(fd);return -1;}return errno==ENOENT?0:-1;}
    size_t n=strlen(identity);
    if(fd>=0){char buf[256];ssize_t bytes=read(fd,buf,sizeof(buf));close(fd);return bytes==(ssize_t)n&&!memcmp(buf,identity,n)?0:-1;}
    if(errno!=ENOENT||n>=256)return -1;
    const char*files[]={TABLE,CURRENT,FROZEN,HISTORY};
    struct stat st;
    for(unsigned i=0;i<4;i++)if(!fstatat(dir,files[i],&st,AT_SYMLINK_NOFOLLOW)||errno!=ENOENT)return -1;
    fd=openat(dir,IDENTITY,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0)return -1;
    int rc=full_write(fd,identity,n)||db_sync_data(fd)||fsync(dir);close(fd);return rc?-1:0;
}
lsm_tree*lsm_open(const char*directory,size_t limit){return lsm_open_cluster(directory,limit,NULL,0);}
lsm_tree*lsm_open_cluster(const char*directory,size_t limit,const char*identity,int follower){
    if(!limit||mkdir_parent(directory))return NULL;
    lsm_tree*t=calloc(1,sizeof(*t));if(!t)return NULL;
    t->dir=t->wal=-1;t->limit=limit;t->cluster=identity!=NULL;t->follower=follower;
    if(pthread_mutex_init(&t->mutex,NULL)){free(t);return NULL;}
    if(pthread_cond_init(&t->condition,NULL)){pthread_mutex_destroy(&t->mutex);free(t);return NULL;}
    t->active=memtable_create();if(!t->active)goto bad;
    t->dir=open(directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(t->dir<0||flock(t->dir,LOCK_EX|LOCK_NB)||identity_check(t->dir,identity))goto bad;
    if(sstable_open(t->dir,TABLE,&t->disk)<0||sstable_clear_seq(t->disk))goto bad;
    uint64_t last=0;
    if(t->cluster){
        if(wal_replay(t->dir,HISTORY,&last,replay,t)||last<sstable_seq(t->disk))goto bad;
    }else if(wal_replay(t->dir,FROZEN,&last,replay,t)||wal_replay(t->dir,CURRENT,&last,replay,t))goto bad;
    t->seq=sstable_seq(t->disk);
    if(last>t->seq){
        sstable*next=NULL;if(compact(t,t->active,t->disk,&next))goto bad;
        sstable_close(t->disk);t->disk=next;memtable_clear(t->active,0);t->seq=last;t->compactions++;
    }
    /* All recovered mutations are now covered by a synced L1. */
    if(remove_file(t->dir,FROZEN)||remove_file(t->dir,CURRENT)||remove_file(t->dir,L0)||remove_file(t->dir,L1)||fsync(t->dir))goto bad;
    if(t->cluster){
        t->wal=openat(t->dir,HISTORY,O_RDWR|O_APPEND|O_CLOEXEC|O_NOFOLLOW);
        if(t->wal<0&&errno==ENOENT&&!t->seq)t->wal=wal_open_new(t->dir,HISTORY);
    }else t->wal=wal_open_new(t->dir,CURRENT);
    if(t->wal<0)goto bad;
    uint64_t count=sstable_count(t->disk);
#if SIZE_MAX < UINT64_MAX
    if(count>SIZE_MAX)goto bad;
#endif
    t->count=(size_t)count;
    if(pthread_create(&t->thread,NULL,background,t))goto bad;
    return t;
bad:fprintf(stderr,"event=storage_open_failed directory=%s\n",directory);
    if(t->wal>=0)close(t->wal);
    if(t->dir>=0)close(t->dir);
    sstable_close(t->disk);memtable_destroy(t->active);pthread_cond_destroy(&t->condition);pthread_mutex_destroy(&t->mutex);free(t);return NULL;
}
void lsm_close(lsm_tree*t){
    if(!t)return;
    pthread_mutex_lock(&t->mutex);t->stop=1;pthread_cond_broadcast(&t->condition);pthread_mutex_unlock(&t->mutex);
    pthread_join(t->thread,NULL);close(t->wal);close(t->dir);
    memtable_destroy(t->active);memtable_destroy(t->immutable);sstable_close(t->disk);pthread_cond_destroy(&t->condition);pthread_mutex_destroy(&t->mutex);free(t);
}
static int lookup(lsm_tree*t,const void*k,size_t kn,db_record*r,unsigned char**owned){
    *owned=NULL;const db_record*x=memtable_get(t->active,k,kn);
    if(x){*r=*x;return 1;}if(memtable_clear_seq(t->active))return 0;
    if(t->immutable){
        x=memtable_get(t->immutable,k,kn);if(x){*r=*x;return 1;}if(memtable_clear_seq(t->immutable))return 0;
    }
    return sstable_get(t->disk,k,kn,r,owned);
}
static db_status mutate(lsm_tree*t,unsigned op,const void*k,size_t kn,const void*v,size_t vn,uint64_t replica_seq){
    pthread_mutex_lock(&t->mutex);db_status result=DB_INTERNAL;
    while(!t->failed&&t->immutable&&memtable_bytes(t->active)>=t->limit)pthread_cond_wait(&t->condition,&t->mutex);
    if(t->failed||t->seq==UINT64_MAX||(t->follower!=(replica_seq!=0))||(replica_seq&&replica_seq!=t->seq+1))goto done;
    int present=0;
    if(op!=WAL_CLEAR){
        db_record old;unsigned char*owned=NULL;int found=lookup(t,k,kn,&old,&owned);
        if(found<0){free(owned);fail(t);goto done;}
        present=found&&!old.tombstone;free(owned);
        if(op==WAL_DELETE&&!present){if(replica_seq)fail(t);else result=DB_NOT_FOUND;goto done;}
    }
    db_record r={k,v,(uint32_t)kn,(uint32_t)vn,t->seq+1,op==WAL_DELETE};
    if(wal_append(t->wal,op,r)){fail(t);goto done;}
    t->seq++;
    if(op==WAL_CLEAR){memtable_clear(t->active,t->seq);t->count=0;}
    else {
        if(memtable_set(t->active,r)){fail(t);goto done;}
        if(op==WAL_DELETE)t->count--;else if(!present)t->count++;
    }
    if(!t->immutable&&(memtable_bytes(t->active)>=t->limit||op==WAL_CLEAR)&&freeze(t)){fail(t);goto done;}
    result=DB_OK;
done:pthread_mutex_unlock(&t->mutex);return result;
}
db_status lsm_put(lsm_tree*t,const void*k,size_t kn,const void*v,size_t vn){if(!kn||kn>DB_KEY_MAX||vn>DB_VALUE_MAX)return DB_BAD_REQUEST;return mutate(t,WAL_PUT,k,kn,v,vn,0);}
db_status lsm_delete(lsm_tree*t,const void*k,size_t kn){if(!kn||kn>DB_KEY_MAX)return DB_BAD_REQUEST;return mutate(t,WAL_DELETE,k,kn,NULL,0,0);}
db_status lsm_clear(lsm_tree*t){return mutate(t,WAL_CLEAR,NULL,0,NULL,0,0);}
db_status lsm_get(lsm_tree*t,const void*k,size_t kn,db_blob*out){
    *out=(db_blob){0};pthread_mutex_lock(&t->mutex);db_status rc=DB_INTERNAL;
    if(!t->failed){
        db_record r;unsigned char*owned=NULL;int found=lookup(t,k,kn,&r,&owned);
        if(found<0)fail(t);else if(!found||r.tombstone)rc=DB_NOT_FOUND;
        else {out->data=malloc(r.vn?r.vn:1);if(out->data){out->len=r.vn;if(r.vn)memcpy(out->data,r.value,r.vn);rc=DB_OK;}}
        free(owned);
    }
    pthread_mutex_unlock(&t->mutex);return rc;
}
db_status lsm_exists(lsm_tree*t,const void*k,size_t kn,int*exists){
    pthread_mutex_lock(&t->mutex);db_status rc=DB_INTERNAL;
    if(!t->failed){db_record r;unsigned char*p=NULL;int found=lookup(t,k,kn,&r,&p);if(found<0)fail(t);else{*exists=found&&!r.tombstone;rc=DB_OK;}free(p);}
    pthread_mutex_unlock(&t->mutex);return rc;
}
db_status lsm_count(lsm_tree*t,size_t*out){pthread_mutex_lock(&t->mutex);*out=t->count;int ok=!t->failed;pthread_mutex_unlock(&t->mutex);return ok?DB_OK:DB_INTERNAL;}
db_status lsm_save(lsm_tree*t){
    pthread_mutex_lock(&t->mutex);
    while(t->immutable&&!t->failed)pthread_cond_wait(&t->condition,&t->mutex);
    if(!t->failed&&freeze(t))fail(t);
    while(t->immutable&&!t->failed)pthread_cond_wait(&t->condition,&t->mutex);
    db_status rc=t->failed?DB_INTERNAL:DB_OK;pthread_mutex_unlock(&t->mutex);return rc;
}
lsm_stats lsm_get_stats(lsm_tree*t){
    pthread_mutex_lock(&t->mutex);lsm_stats s={t->count,memtable_bytes(t->active),memtable_bytes(t->immutable),t->seq,sstable_seq(t->disk),t->compactions,t->failed};pthread_mutex_unlock(&t->mutex);return s;
}
db_status lsm_scan(lsm_tree*t,const void*a,size_t an,const void*b,size_t bn,db_blob*out){
    *out=(db_blob){0};if(key_compare(a,an,b,bn)>0)return DB_BAD_REQUEST;
    pthread_mutex_lock(&t->mutex);db_status rc=DB_INTERNAL;
    if(t->failed){pthread_mutex_unlock(&t->mutex);return rc;}
    const mem_node*active=memtable_first(t->active),*imm=memtable_clear_seq(t->active)?NULL:memtable_first(t->immutable);
    sst_iter disk;sst_iter_init(&disk,(memtable_clear_seq(t->active)||memtable_clear_seq(t->immutable))?NULL:t->disk);
    int d=sst_iter_next(&disk);unsigned char*body=NULL;size_t used=0,capacity=0;
    while(d>=0){
        const db_record*x=memtable_record(active),*y=memtable_record(imm),*z=d?&disk.record:NULL;
        const db_record*r=x;
        if(y&&(!r||key_compare(y->key,y->kn,r->key,r->kn)<0))r=y;
        if(z&&(!r||key_compare(z->key,z->kn,r->key,r->kn)<0))r=z;
        if(!r||key_compare(r->key,r->kn,b,bn)>0){rc=DB_OK;break;}
        if(!r->tombstone&&key_compare(r->key,r->kn,a,an)>=0){
            size_t need=8+(size_t)r->kn+r->vn;
            if(need>DB_BODY_MAX-used){rc=DB_LIMIT;break;}
            if(used+need>capacity){size_t cap=capacity?capacity:1024;while(cap<used+need)cap*=2;unsigned char*p=realloc(body,cap);if(!p)break;body=p;capacity=cap;}
            db_write_u32(body+used,r->kn);db_write_u32(body+used+4,r->vn);used+=8;memcpy(body+used,r->key,r->kn);used+=r->kn;if(r->vn)memcpy(body+used,r->value,r->vn);used+=r->vn;
        }
        int ax=x&&key_compare(x->key,x->kn,r->key,r->kn)==0;
        int iy=y&&key_compare(y->key,y->kn,r->key,r->kn)==0;
        int dz=z&&key_compare(z->key,z->kn,r->key,r->kn)==0;
        if(ax)active=memtable_next(active);
        if(iy)imm=memtable_next(imm);
        if(dz)d=sst_iter_next(&disk);
    }
    if(d<0)fail(t);
    if(rc==DB_OK)*out=(db_blob){body,used};else free(body);
    sst_iter_destroy(&disk);pthread_mutex_unlock(&t->mutex);return rc;
}

int lsm_history_position(lsm_tree*t,uint64_t*seq,uint64_t*offset){
    pthread_mutex_lock(&t->mutex);struct stat st;int rc=-1;
    if(t->cluster&&!t->failed&&!fstat(t->wal,&st)&&st.st_size>=0){*seq=t->seq;*offset=(uint64_t)st.st_size;rc=0;}
    pthread_mutex_unlock(&t->mutex);return rc;
}
db_status lsm_history_fetch(lsm_tree*t,uint64_t seq,uint64_t off,db_blob*out){
    *out=(db_blob){0};pthread_mutex_lock(&t->mutex);db_status rc=DB_INTERNAL;
    if(t->cluster&&!t->follower&&!t->failed){
        if(seq>t->seq||seq==UINT64_MAX)rc=DB_BAD_REQUEST;
        else {
            db_blob raw={0};int result=wal_fetch(t->wal,off,seq+1,&raw);
            if(result<0||(result==0&&seq!=t->seq)||(result==1&&seq==t->seq))rc=DB_BAD_REQUEST;
            else {
                out->data=malloc(8+raw.len);if(out->data){db_write_u64(out->data,t->seq);if(raw.len)memcpy(out->data+8,raw.data,raw.len);out->len=8+raw.len;rc=DB_OK;}
            }
            free(raw.data);
        }
    }
    pthread_mutex_unlock(&t->mutex);return rc;
}
db_status lsm_apply_replication(lsm_tree*t,unsigned op,db_record r){
    if(!r.seq||op<WAL_PUT||op>WAL_CLEAR)return DB_BAD_REQUEST;
    return mutate(t,op,r.key,r.kn,r.value,r.vn,r.seq);
}
