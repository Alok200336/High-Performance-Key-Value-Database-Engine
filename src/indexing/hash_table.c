#include "hash_table.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#define SHARDS 64u
#define INITIAL_BUCKETS 64u
typedef struct entry { struct entry *next; uint64_t hash; size_t klen,vlen; unsigned char *key,*value; } entry;
typedef struct { pthread_rwlock_t lock; entry **buckets; size_t cap,count; } shard;
struct db_table { shard shards[SHARDS]; db_pool pool; atomic_size_t count; };
static uint64_t hash_key(const void *key,size_t n){
    const unsigned char *p=key; uint64_t h=UINT64_C(14695981039346656037);
    for(size_t i=0;i<n;i++){h^=p[i];h*=UINT64_C(1099511628211);}
    h^=h>>33;h*=UINT64_C(0xff51afd7ed558ccd);h^=h>>33;
    return h;
}
static size_t bucket(uint64_t h,size_t cap){return (size_t)(h>>6)&(cap-1);}
static entry **find(shard *s,uint64_t h,const void *k,size_t n){
    entry **p=&s->buckets[bucket(h,s->cap)];
    for(;*p;p=&(*p)->next)if((*p)->hash==h&&(*p)->klen==n&&!memcmp((*p)->key,k,n))break;
    return p;
}
static void resize(shard *s){
    if(s->count<=s->cap*2||s->cap>SIZE_MAX/2/sizeof(entry*))return;
    size_t cap=s->cap*2;entry **b=calloc(cap,sizeof(*b));if(!b)return;
    for(size_t i=0;i<s->cap;i++){
        entry *e=s->buckets[i];while(e){entry *next=e->next;size_t j=bucket(e->hash,cap);e->next=b[j];b[j]=e;e=next;}
    }
    free(s->buckets);s->buckets=b;s->cap=cap;
}
static void release(db_table *t,entry *e){free(e->key);free(e->value);pool_free(&t->pool,e);}
db_table *db_table_create(void){
    db_table *t=calloc(1,sizeof(*t));if(!t)return NULL;
    if(pool_init(&t->pool,sizeof(entry),256)){free(t);return NULL;}
    atomic_init(&t->count,0);
    unsigned i=0;
    for(;i<SHARDS;i++){
        shard *s=&t->shards[i];s->cap=INITIAL_BUCKETS;s->buckets=calloc(s->cap,sizeof(entry*));
        if(!s->buckets)break;
        if(pthread_rwlock_init(&s->lock,NULL)){free(s->buckets);break;}
    }
    if(i==SHARDS)return t;
    while(i){shard *s=&t->shards[--i];pthread_rwlock_destroy(&s->lock);free(s->buckets);}
    pool_destroy(&t->pool);free(t);return NULL;
}
static void lock_all(db_table*t,int write){for(unsigned i=0;i<SHARDS;i++){if(write)pthread_rwlock_wrlock(&t->shards[i].lock);else pthread_rwlock_rdlock(&t->shards[i].lock);}}
static void unlock_all(db_table*t){for(unsigned i=SHARDS;i>0;i--)pthread_rwlock_unlock(&t->shards[i-1].lock);}
void db_flush(db_table*t){
    lock_all(t,1);
    for(unsigned i=0;i<SHARDS;i++){
        shard*s=&t->shards[i];
        for(size_t j=0;j<s->cap;j++){entry*e=s->buckets[j];while(e){entry*next=e->next;release(t,e);e=next;}s->buckets[j]=NULL;}
        s->count=0;
    }
    atomic_store(&t->count,0);unlock_all(t);
}
void db_table_destroy(db_table*t){
    if(!t)return;
    db_flush(t);
    for(unsigned i=0;i<SHARDS;i++){pthread_rwlock_destroy(&t->shards[i].lock);free(t->shards[i].buckets);}
    pool_destroy(&t->pool);free(t);
}
static unsigned char *copy(const void*p,size_t n){unsigned char*x=malloc(n?n:1);if(x&&n)memcpy(x,p,n);return x;}
db_status db_put(db_table*t,const void*k,size_t kn,const void*v,size_t vn){
    if(!kn||kn>DB_KEY_MAX||vn>DB_VALUE_MAX)return DB_BAD_REQUEST;
    unsigned char*value=copy(v,vn);if(!value)return DB_INTERNAL;
    uint64_t h=hash_key(k,kn);shard*s=&t->shards[h&(SHARDS-1)];
    pthread_rwlock_wrlock(&s->lock);
    entry **p=find(s,h,k,kn);
    if(*p){free((*p)->value);(*p)->value=value;(*p)->vlen=vn;}
    else {
        unsigned char*key=copy(k,kn);entry*e=key?pool_alloc(&t->pool):NULL;
        if(!e){free(key);free(value);pthread_rwlock_unlock(&s->lock);return DB_INTERNAL;}
        *e=(entry){NULL,h,kn,vn,key,value};*p=e;s->count++;atomic_fetch_add(&t->count,1);resize(s);
    }
    pthread_rwlock_unlock(&s->lock);return DB_OK;
}
db_status db_get(db_table*t,const void*k,size_t kn,db_blob*out){
    *out=(db_blob){0};uint64_t h=hash_key(k,kn);shard*s=&t->shards[h&(SHARDS-1)];
    pthread_rwlock_rdlock(&s->lock);entry*e=*find(s,h,k,kn);db_status result=DB_NOT_FOUND;
    if(e){out->data=copy(e->value,e->vlen);if(out->data){out->len=e->vlen;result=DB_OK;}else result=DB_INTERNAL;}
    pthread_rwlock_unlock(&s->lock);return result;
}
int db_exists(db_table*t,const void*k,size_t kn){
    uint64_t h=hash_key(k,kn);shard*s=&t->shards[h&(SHARDS-1)];
    pthread_rwlock_rdlock(&s->lock);int found=*find(s,h,k,kn)!=NULL;pthread_rwlock_unlock(&s->lock);return found;
}
db_status db_delete(db_table*t,const void*k,size_t kn){
    uint64_t h=hash_key(k,kn);shard*s=&t->shards[h&(SHARDS-1)];
    pthread_rwlock_wrlock(&s->lock);entry**p=find(s,h,k,kn);entry*e=*p;
    if(e){*p=e->next;s->count--;atomic_fetch_sub(&t->count,1);release(t,e);}
    pthread_rwlock_unlock(&s->lock);return e?DB_OK:DB_NOT_FOUND;
}
size_t db_count(db_table*t){return atomic_load(&t->count);}
pool_stats db_table_pool_stats(db_table*t){return pool_get_stats(&t->pool);}
static int cmp_key(const void*a,size_t an,const void*b,size_t bn){
    size_t n=an<bn?an:bn;int c=memcmp(a,b,n);return c?c:(an>bn)-(an<bn);
}
static int cmp_entry(const void*a,const void*b){
    const entry*x=*(entry*const*)a,*y=*(entry*const*)b;return cmp_key(x->key,x->klen,y->key,y->klen);
}
static int in_range(entry*e,const void*a,size_t an,const void*b,size_t bn){return cmp_key(e->key,e->klen,a,an)>=0&&cmp_key(e->key,e->klen,b,bn)<=0;}
db_status db_scan(db_table*t,const void*a,size_t an,const void*b,size_t bn,db_blob*out){
    *out=(db_blob){0};if(cmp_key(a,an,b,bn)>0)return DB_BAD_REQUEST;
    lock_all(t,0);size_t n=0,total=0;
    for(unsigned i=0;i<SHARDS;i++)for(size_t j=0;j<t->shards[i].cap;j++)for(entry*e=t->shards[i].buckets[j];e;e=e->next)
        if(in_range(e,a,an,b,bn)){size_t bytes=8+e->klen+e->vlen;if(bytes>DB_BODY_MAX-total){unlock_all(t);return DB_LIMIT;}total+=bytes;n++;}
    if(!n){unlock_all(t);return DB_OK;}
    db_arena arena;arena_init(&arena,4096);entry**items=arena_alloc(&arena,n*sizeof(*items));
    unsigned char*body=malloc(total);
    if(!items||!body){free(body);arena_destroy(&arena);unlock_all(t);return DB_INTERNAL;}
    size_t k=0;
    for(unsigned i=0;i<SHARDS;i++)for(size_t j=0;j<t->shards[i].cap;j++)for(entry*e=t->shards[i].buckets[j];e;e=e->next)
        if(in_range(e,a,an,b,bn))items[k++]=e;
    qsort(items,n,sizeof(*items),cmp_entry);size_t pos=0;
    for(size_t i=0;i<n;i++){entry*e=items[i];db_write_u32(body+pos,(uint32_t)e->klen);db_write_u32(body+pos+4,(uint32_t)e->vlen);pos+=8;memcpy(body+pos,e->key,e->klen);pos+=e->klen;memcpy(body+pos,e->value,e->vlen);pos+=e->vlen;}
    arena_destroy(&arena);unlock_all(t);*out=(db_blob){body,total};return DB_OK;
}
