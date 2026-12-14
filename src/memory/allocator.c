#include "allocator.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
struct pool_slab { pool_slab *next; max_align_t align; unsigned char data[]; };
static size_t aligned(size_t n) {
    const size_t a=_Alignof(max_align_t);
    if(n>SIZE_MAX-(a-1)) return 0;
    return (n+a-1)/a*a;
}
int pool_init(db_pool *p,size_t size,size_t n) {
    memset(p,0,sizeof(*p));
    if(!size||!n) return -1;
    p->object_size=size; p->stride=aligned(size<sizeof(void*)?sizeof(void*):size);
    if(!p->stride||n>(SIZE_MAX-sizeof(pool_slab))/p->stride) return -1;
    p->per_slab=n; return pthread_mutex_init(&p->lock,NULL);
}
void *pool_alloc(db_pool *p) {
    pthread_mutex_lock(&p->lock);
    if(!p->free_list) {
        pool_slab *s=malloc(sizeof(*s)+p->stride*p->per_slab);
        if(!s){pthread_mutex_unlock(&p->lock);return NULL;}
        s->next=p->slabs;p->slabs=s;
        for(size_t i=0;i<p->per_slab;i++){
            void *x=s->data+i*p->stride;
            memcpy(x,&p->free_list,sizeof(void*));p->free_list=x;
        }
        p->reserved+=p->per_slab;
    }
    void *ptr=p->free_list; memcpy(&p->free_list,ptr,sizeof(void*));
    p->live++;p->allocations++;if(p->live>p->peak)p->peak=p->live;
    pthread_mutex_unlock(&p->lock);return ptr;
}
void pool_free(db_pool *p,void *ptr) {
    if(!ptr)return;
    pthread_mutex_lock(&p->lock);
    memcpy(ptr,&p->free_list,sizeof(void*));p->free_list=ptr;p->live--;
    pthread_mutex_unlock(&p->lock);
}
pool_stats pool_get_stats(db_pool *p) {
    pthread_mutex_lock(&p->lock);
    pool_stats s={p->object_size,p->stride,p->reserved,p->live,p->peak,p->allocations};
    pthread_mutex_unlock(&p->lock);return s;
}
void pool_destroy(db_pool *p) {
    pool_slab *s=p->slabs;while(s){pool_slab *next=s->next;free(s);s=next;}
    pthread_mutex_destroy(&p->lock);
}
struct arena_chunk { arena_chunk *next; size_t used,capacity; max_align_t align; unsigned char data[]; };
void arena_init(db_arena *a,size_t chunk_size) { *a=(db_arena){NULL,chunk_size?chunk_size:4096}; }
void *arena_alloc(db_arena *a,size_t bytes) {
    size_t n=aligned(bytes?bytes:1);if(!n)return NULL;
    arena_chunk *c=a->head;
    if(!c||n>c->capacity-c->used){
        size_t cap=n>a->chunk_size?n:a->chunk_size;
        if(cap>SIZE_MAX-sizeof(*c))return NULL;
        c=malloc(sizeof(*c)+cap);if(!c)return NULL;
        c->next=a->head;c->used=0;c->capacity=cap;a->head=c;
    }
    void *p=c->data+c->used;c->used+=n;return p;
}
void arena_destroy(db_arena *a){
    while(a->head){arena_chunk *c=a->head;a->head=c->next;free(c);}
}
