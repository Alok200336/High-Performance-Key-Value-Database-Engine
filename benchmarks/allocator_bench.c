#include "allocator.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define BATCH 4096
#define ROUNDS 500
static uint64_t ns(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+(uint64_t)t.tv_nsec;}
int main(void){
    db_pool pool;if(pool_init(&pool,64,256))return 1;void *items[BATCH];volatile unsigned sum=0;
    for(int mode=0;mode<2;mode++){
        uint64_t start=ns();
        for(unsigned r=0;r<ROUNDS;r++){
            for(unsigned i=0;i<BATCH;i++){items[i]=mode?pool_alloc(&pool):malloc(64);if(!items[i])return 1;memset(items[i],(int)(i&255),64);}
            for(unsigned i=0;i<BATCH;i++){sum+=*(unsigned char*)items[i];if(mode)pool_free(&pool,items[i]);else free(items[i]);}
        }
        printf("{\"allocator\":\"%s\",\"pairs\":%u,\"ns_per_pair\":%.2f}\n",mode?"pool":"malloc",BATCH*ROUNDS,(double)(ns()-start)/(BATCH*ROUNDS));
    }
    pool_destroy(&pool);return sum==0;
}
