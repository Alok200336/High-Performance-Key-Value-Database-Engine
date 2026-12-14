#include "memtable.h"
#include <stdlib.h>
#include <string.h>
#define LEVELS 12
struct mem_node { db_record record; unsigned level; mem_node *next[LEVELS]; unsigned char data[]; };
struct memtable { mem_node *head[LEVELS]; size_t count,bytes; uint64_t max_seq,clear; uint32_t rng; };
memtable*memtable_create(void){memtable*m=calloc(1,sizeof(*m));if(m)m->rng=UINT32_C(2463534242);return m;}
void memtable_clear(memtable*m,uint64_t seq){
    mem_node*n=m->head[0];while(n){mem_node*next=n->next[0];free(n);n=next;}
    memset(m->head,0,sizeof(m->head));m->count=m->bytes=0;m->clear=m->max_seq=seq;
}
void memtable_destroy(memtable*m){if(m){memtable_clear(m,0);free(m);}}
static unsigned level(memtable*m){
    unsigned r=1;uint32_t x=m->rng;x^=x<<13;x^=x>>17;x^=x<<5;m->rng=x;
    while(r<LEVELS&&(x&3u)==0){r++;x>>=2;}return r;
}
static mem_node*find(memtable*m,const void*k,size_t kn,mem_node **prev){
    mem_node*n=NULL;
    for(int l=LEVELS-1;l>=0;l--){
        mem_node*p=n?n->next[l]:m->head[l];
        while(p&&key_compare(p->record.key,p->record.kn,k,kn)<0){n=p;p=n->next[l];}
        if(prev)prev[l]=n;
    }
    mem_node*p=n?n->next[0]:m->head[0];return p&&key_compare(p->record.key,p->record.kn,k,kn)==0?p:NULL;
}
const db_record*memtable_get(memtable*m,const void*k,size_t kn){mem_node*n=find(m,k,kn,NULL);return n?&n->record:NULL;}
int memtable_set(memtable*m,db_record r){
    if(!r.kn||r.kn>DB_KEY_MAX||r.vn>DB_VALUE_MAX||(r.tombstone&&r.vn))return -1;
    mem_node*prev[LEVELS];mem_node*old=find(m,r.key,r.kn,prev);
    unsigned l=old?old->level:level(m);if(!l||l>LEVELS)return -1;size_t bytes=sizeof(mem_node)+r.kn+r.vn;
    mem_node*n=calloc(1,bytes);if(!n)return -1;
    n->level=l;n->record=r;n->record.key=n->data;n->record.value=n->data+r.kn;
    memcpy(n->data,r.key,r.kn);if(r.vn)memcpy(n->data+r.kn,r.value,r.vn);
    unsigned i=0;do{mem_node**next=prev[i]?&prev[i]->next[i]:&m->head[i];n->next[i]=old?old->next[i]:*next;*next=n;}while(++i<l);
    if(old){m->bytes-=sizeof(*old)+old->record.kn+old->record.vn;free(old);}else m->count++;
    m->bytes+=bytes;if(r.seq>m->max_seq)m->max_seq=r.seq;return 0;
}
const mem_node*memtable_first(memtable*m){return m?m->head[0]:NULL;}
const mem_node*memtable_next(const mem_node*n){return n?n->next[0]:NULL;}
const db_record*memtable_record(const mem_node*n){return n?&n->record:NULL;}
size_t memtable_bytes(memtable*m){return m?m->bytes:0;}
size_t memtable_count(memtable*m){return m?m->count:0;}
uint64_t memtable_seq(memtable*m){return m?m->max_seq:0;}
uint64_t memtable_clear_seq(memtable*m){return m?m->clear:0;}
