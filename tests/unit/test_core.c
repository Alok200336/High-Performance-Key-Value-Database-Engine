#include "allocator.h"
#include "hash_table.h"
#include "protocol.h"
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void allocator(void){
    db_pool p;assert(!pool_init(&p,37,4));void*ptr[9];
    for(size_t i=0;i<9;i++){ptr[i]=pool_alloc(&p);assert(ptr[i]&&(uintptr_t)ptr[i]%_Alignof(max_align_t)==0);memset(ptr[i],(int)i,37);}
    pool_stats s=pool_get_stats(&p);assert(s.live==9&&s.reserved==12&&s.peak==9);
    pool_free(&p,ptr[2]);void*q=pool_alloc(&p);assert(q==ptr[2]);
    for(size_t i=0;i<9;i++)pool_free(&p,ptr[i]);
    assert(pool_get_stats(&p).live==0);pool_destroy(&p);
    db_arena a;arena_init(&a,64);void*x=arena_alloc(&a,3),*y=arena_alloc(&a,2048);assert(x&&y&&x!=y);assert((uintptr_t)x%_Alignof(max_align_t)==0&&(uintptr_t)y%_Alignof(max_align_t)==0);assert(!arena_alloc(&a,SIZE_MAX));arena_destroy(&a);
}
static void protocol(void){
    unsigned char buf[DB_HEADER];db_header h={PUT,3,65536},d;
    db_encode(buf,h);assert(!db_decode(buf,&d,0)&&d.code==h.code&&d.key_len==h.key_len&&d.value_len==h.value_len);assert(db_validate_request(d));
    buf[6]=1;assert(db_decode(buf,&d,0));buf[6]=0;buf[0]='X';assert(db_decode(buf,&d,0));
    db_encode(buf,(db_header){GET,DB_KEY_MAX+1,0});assert(db_decode(buf,&d,0));
    assert(!db_validate_request((db_header){GET,2,1})&&!db_validate_request((db_header){0,0,0}));
}
typedef struct {db_table*t;unsigned id;} arg;
static void*thread(void*data){
    arg*a=data;for(unsigned i=0;i<4000;i++){
        char k[32],v[32];int kn=snprintf(k,sizeof(k),"%u/%u",a->id,i),vn=snprintf(v,sizeof(v),"%u",i);
        assert(db_put(a->t,k,(size_t)kn,v,(size_t)vn)==DB_OK);db_blob out;
        assert(db_get(a->t,k,(size_t)kn,&out)==DB_OK&&out.len==(size_t)vn&&!memcmp(v,out.data,out.len));free(out.data);
        if(i%2==0)assert(db_delete(a->t,k,(size_t)kn)==DB_OK);
    }return NULL;
}
static void table(void){
    db_table*t=db_table_create();assert(t);
    assert(db_put(t,"b",1,"old",3)==DB_OK);assert(db_put(t,"b",1,"new",3)==DB_OK);
    unsigned char k[]={0,1},v[]={0,255};assert(db_put(t,k,2,v,2)==DB_OK);db_blob out;
    assert(db_get(t,k,2,&out)==DB_OK&&out.len==2&&!memcmp(out.data,v,2));free(out.data);
    assert(db_put(t,"a",1,"",0)==DB_OK);assert(db_count(t)==3);
    assert(db_scan(t,"a",1,"z",1,&out)==DB_OK&&out.len==21&&out.data[8]=='a'&&out.data[17]=='b');free(out.data);
    assert(db_scan(t,"z",1,"a",1,&out)==DB_BAD_REQUEST);
    assert(db_delete(t,"b",1)==DB_OK&&db_delete(t,"b",1)==DB_NOT_FOUND);
    db_flush(t);assert(db_count(t)==0);assert(db_table_pool_stats(t).live==0);
    pthread_t th[8];arg args[8];
    for(unsigned i=0;i<8;i++){args[i]=(arg){t,i};assert(!pthread_create(&th[i],NULL,thread,&args[i]));}
    for(unsigned i=0;i<8;i++)assert(!pthread_join(th[i],NULL));
    assert(db_count(t)==16000);db_table_destroy(t);
}
int main(void){allocator();protocol();table();puts("PASS core: allocator, protocol, hash, scan, concurrent mutation");}
