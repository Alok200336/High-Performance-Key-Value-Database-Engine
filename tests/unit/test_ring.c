#include "consistent_hash.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    unsigned a[]={1,2,3},b[]={3,2,1},c[]={1,2,3,4},d[]={1,3};
    hash_ring*r=ring_create(a,3,128),*s=ring_create(b,3,128),*t=ring_create(c,4,128),*u=ring_create(d,2,128);assert(r&&s&&t&&u);
    unsigned counts[5]={0},moves=0;char k[32];
    for(unsigned i=0;i<10000;i++){
        int n=snprintf(k,sizeof(k),"user-%u",i);unsigned x=ring_owner(r,k,(size_t)n),y=ring_owner(t,k,(size_t)n),z=ring_owner(u,k,(size_t)n);
        assert(x>=1&&x<=3&&x==ring_owner(s,k,(size_t)n));
        counts[x]++;if(x!=y){moves++;assert(y==4);}
        if(x!=2)assert(z==x);else assert(z==1||z==3);
    }
    assert(counts[1]>2000&&counts[2]>2000&&counts[3]>2000&&moves>1000&&moves<4000);
    printf("PASS ring: placement stable, 10000 keys, %u moved only to added node\n",moves);
    ring_destroy(r);ring_destroy(s);ring_destroy(t);ring_destroy(u);return 0;
}
