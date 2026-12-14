#include "bloom_filter.h"
#include <stdint.h>
static uint64_t hash(const void*k,size_t n){const unsigned char*p=k;uint64_t h=UINT64_C(14695981039346656037);while(n--){h^=*p++;h*=UINT64_C(1099511628211);}return h;}
static uint64_t mix(uint64_t h){h^=h>>33;h*=UINT64_C(0xff51afd7ed558ccd);return (h^(h>>33))|1;}
void bloom_add(unsigned char*b,size_t n,const void*k,size_t len){if(!n)return;uint64_t h=hash(k,len),d=mix(h);for(unsigned i=0;i<7;i++){size_t j=(size_t)((h+i*d)%(n*8));b[j/8]|=(unsigned char)(1u<<(j%8));}}
int bloom_maybe(const unsigned char*b,size_t n,const void*k,size_t len){if(!n)return 1;uint64_t h=hash(k,len),d=mix(h);for(unsigned i=0;i<7;i++){size_t j=(size_t)((h+i*d)%(n*8));if(!(b[j/8]&(1u<<(j%8))))return 0;}return 1;}
