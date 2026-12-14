#include "consistent_hash.h"
#include <stdlib.h>
typedef struct {uint64_t hash;unsigned id;} point;
struct hash_ring{size_t count;point*points;};
static uint64_t hash(const void*k,size_t n){
    const unsigned char*p=k;uint64_t h=UINT64_C(14695981039346656037);
    while(n--){h^=*p++;h*=UINT64_C(1099511628211);}
    h^=h>>33;h*=UINT64_C(0xff51afd7ed558ccd);h^=h>>33;h*=UINT64_C(0xc4ceb9fe1a85ec53);return h^(h>>33);
}
static int cmp(const void*a,const void*b){const point*x=a,*y=b;return x->hash!=y->hash?(x->hash>y->hash)-(x->hash<y->hash):(x->id>y->id)-(x->id<y->id);}
hash_ring*ring_create(const unsigned*nodes,size_t count,unsigned vnodes){
    if(!count||!vnodes||count>1024||vnodes>1024)return NULL;
    hash_ring*r=calloc(1,sizeof(*r));if(!r)return NULL;r->count=count*vnodes;
    r->points=malloc(r->count*sizeof(point));if(!r->points){free(r);return NULL;}
    for(size_t i=0;i<count;i++)for(unsigned j=0;j<vnodes;j++){
        unsigned char key[8];for(unsigned k=0;k<4;k++){key[k]=(unsigned char)(nodes[i]>>(24-8*k));key[k+4]=(unsigned char)(j>>(24-8*k));}
        r->points[i*vnodes+j]=(point){hash(key,sizeof(key)),nodes[i]};
    }
    qsort(r->points,r->count,sizeof(point),cmp);return r;
}
unsigned ring_owner(const hash_ring*r,const void*k,size_t n){
    uint64_t h=hash(k,n);size_t lo=0,hi=r->count;
    while(lo<hi){size_t mid=lo+(hi-lo)/2;if(r->points[mid].hash<h)lo=mid+1;else hi=mid;}
    return r->points[lo==r->count?0:lo].id;
}
void ring_destroy(hash_ring*r){if(r){free(r->points);free(r);}}
