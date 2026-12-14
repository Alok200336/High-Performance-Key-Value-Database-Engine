#include "bloom_filter.h"
#include "memtable.h"
#include "sstable.h"
#include "wal.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static int apply(void*ctx,unsigned op,db_record r){
    memtable*m=ctx;if(op==WAL_CLEAR){memtable_clear(m,r.seq);return 0;}return memtable_set(m,r);
}
static db_record rec(const char*k,const char*v,uint64_t seq,int tomb){return (db_record){(const unsigned char*)k,(const unsigned char*)v,(uint32_t)strlen(k),(uint32_t)strlen(v),seq,tomb};}
int main(void){
    unsigned char bits[4096]={0};char k[32];
    for(unsigned i=0;i<1000;i++){int n=snprintf(k,sizeof(k),"key-%04u",i);bloom_add(bits,sizeof(bits),k,(size_t)n);}
    for(unsigned i=0;i<1000;i++){int n=snprintf(k,sizeof(k),"key-%04u",i);assert(bloom_maybe(bits,sizeof(bits),k,(size_t)n));}
    memtable*m=memtable_create();assert(m);
    for(unsigned i=1000;i>0;i--){snprintf(k,sizeof(k),"key-%04u",i);assert(!memtable_set(m,rec(k,"value",1001-i,0)));}
    assert(memtable_count(m)==1000&&memtable_seq(m)==1000);
    const mem_node*n=memtable_first(m);assert(!memcmp(memtable_record(n)->key,"key-0001",8));
    assert(!memtable_set(m,rec("key-0001","updated",1001,0)));assert(memtable_count(m)==1000);
    char dir[]="/tmp/distributed-db-unit-XXXXXX";assert(mkdtemp(dir));
    int fd=open(dir,O_RDONLY|O_DIRECTORY);assert(fd>=0);
    assert(!sstable_write_l0(fd,"old",m));sstable*old=NULL;assert(!sstable_open(fd,"old",&old)&&sstable_count(old)==1000);
    db_record r;unsigned char*owned=NULL;assert(sstable_get(old,"key-0320",8,&r,&owned)==1&&r.vn==5&&!memcmp(r.value,"value",5));free(owned);
    assert(sstable_get(old,"key-no",6,&r,&owned)==0);
    memtable_clear(m,0);assert(!memtable_set(m,rec("key-0001","",1002,1)));assert(!memtable_set(m,rec("key-0320","update",1003,0)));
    assert(!sstable_write_l0(fd,"new",m));sstable*newer=NULL,*merged=NULL;assert(!sstable_open(fd,"new",&newer));
    assert(!sstable_merge(fd,"merged",old,newer));assert(!sstable_open(fd,"merged",&merged)&&sstable_count(merged)==999&&sstable_seq(merged)==1003);
    assert(sstable_get(merged,"key-0001",8,&r,&owned)==0);
    assert(sstable_get(merged,"key-0320",8,&r,&owned)==1&&r.vn==6&&!memcmp(r.value,"update",6));free(owned);
    sstable_close(old);sstable_close(newer);sstable_close(merged);
    int wal=wal_open_new(fd,"wal");assert(wal>=0);
    assert(!wal_append(wal,WAL_PUT,rec("a","b",1,0)));assert(!wal_append(wal,WAL_DELETE,rec("a","",2,1)));
    assert(write(wal,"WAL",3)==3);close(wal);memtable_clear(m,0);
    uint64_t last=0;assert(!wal_replay(fd,"wal",&last,apply,m)&&last==2&&memtable_get(m,"a",1)->tombstone);
    wal=openat(fd,"wal",O_RDWR);assert(wal>=0);unsigned char byte='X';assert(pwrite(wal,&byte,1,32)==1);close(wal);
    last=0;assert(wal_replay(fd,"wal",&last,apply,m)<0);
    const char*names[]={"old","new","merged","wal"};for(unsigned i=0;i<4;i++)assert(!unlinkat(fd,names[i],0));close(fd);assert(!rmdir(dir));
    memtable_destroy(m);puts("PASS storage unit: skip list, Bloom, WAL CRC/torn tail, SSTable index and compaction");
}
