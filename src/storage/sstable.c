#include "db_platform.h"
#include "sstable.h"
#include "bloom_filter.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define SH 48u
#define RH 24u
#define SF 40u
#define BLOCK 32u
#define BLOOM_MAX (8u*1024u*1024u)
typedef struct {uint64_t offset;uint32_t len;unsigned char*key;} index_entry;
struct sstable{int fd;uint64_t count,seq,clear,index_off;uint32_t index_count,bloom_len;index_entry*index;unsigned char*bloom;};
uint64_t sstable_seq(sstable*t){return t?t->seq:0;}
uint64_t sstable_count(sstable*t){return t?t->count:0;}
uint64_t sstable_clear_seq(sstable*t){return t?t->clear:0;}
void sstable_close(sstable*t){if(!t)return;for(uint32_t i=0;i<t->index_count;i++)free(t->index[i].key);free(t->index);free(t->bloom);close(t->fd);free(t);}
static int record_read(sstable*t,uint64_t*off,db_record*r,unsigned char**owned){
    if(*off==t->index_off)return 0;
    if(*off>t->index_off||t->index_off-*off<RH)return -1;
    unsigned char h[RH];if(full_pread(t->fd,h,RH,*off))return -1;
    uint32_t kn=db_read_u32(h),vn=db_read_u32(h+4),flags=db_read_u32(h+16),crc=db_read_u32(h+20);uint64_t seq=db_read_u64(h+8);
    size_t n=(size_t)kn+vn;
    if(!kn||kn>DB_KEY_MAX||vn>DB_VALUE_MAX||flags>1||(flags&&vn)||!seq||seq>t->seq||n>t->index_off-*off-RH)return -1;
    unsigned char*p=malloc(n);if(!p)return -1;
    if(full_pread(t->fd,p,n,*off+RH)||checksum_extend(checksum_extend(0,h,20),p,n)!=crc){free(p);return -1;}
    *r=(db_record){p,p+kn,kn,vn,seq,(int)flags};*owned=p;*off+=RH+n;return 1;
}
void sst_iter_init(sst_iter*i,sstable*t){*i=(sst_iter){.table=t,.offset=SH};}
int sst_iter_next(sst_iter*i){free(i->owned);i->owned=NULL;if(!i->table)return 0;return record_read(i->table,&i->offset,&i->record,&i->owned);}
void sst_iter_destroy(sst_iter*i){free(i->owned);i->owned=NULL;}
int sstable_open(int dir,const char*name,sstable**out){
    *out=NULL;int fd=openat(dir,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);if(fd<0)return errno==ENOENT?1:-1;
    struct stat st;unsigned char h[SH],footer[SF];
    if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<(off_t)(SH+SF)||full_pread(fd,h,SH,0)||full_pread(fd,footer,SF,(uint64_t)st.st_size-SF)){close(fd);return -1;}
    if(memcmp(h,"DKVSST1",8)||db_read_u32(h+8)!=1||db_read_u32(h+12)>1||db_read_u32(h+40)!=checksum_extend(0,h,40)||db_read_u32(h+44)||memcmp(footer,"DKVEND1",8)||db_read_u32(footer+36)!=checksum_extend(0,footer,36)){close(fd);return -1;}
    uint64_t count=db_read_u64(h+16),seq=db_read_u64(h+24),clear=db_read_u64(h+32),io=db_read_u64(footer+8),bo=db_read_u64(footer+16),end=(uint64_t)st.st_size-SF;
    uint32_t bl=db_read_u32(footer+24),ic=db_read_u32(footer+28),crc=db_read_u32(footer+32);
    if(clear>seq||io<SH||io>bo||bo>end||bl!=end-bo||!bl||bl>BLOOM_MAX||count>(io-SH)/(RH+1)||ic!=(count+BLOCK-1)/BLOCK||ic>(bo-io)/13){close(fd);return -1;}
    sstable*t=calloc(1,sizeof(*t));if(!t){close(fd);return -1;}
    *t=(sstable){fd,count,seq,clear,io,0,bl,NULL,NULL};
    t->index=calloc(ic?ic:1,sizeof(index_entry));t->bloom=malloc(bl);
    if(!t->index||!t->bloom)goto fail;
    uint64_t pos=io;uint32_t computed=0;
    for(uint32_t i=0;i<ic;i++){
        unsigned char x[12];if(bo-pos<12||full_pread(fd,x,12,pos))goto fail;
        uint64_t off=db_read_u64(x);uint32_t kn=db_read_u32(x+8);pos+=12;
        if(off<SH||off>=io||!kn||kn>DB_KEY_MAX||kn>bo-pos)goto fail;
        unsigned char*k=malloc(kn);if(!k)goto fail;
        if(full_pread(fd,k,kn,pos)){free(k);goto fail;}
        t->index[i]=(index_entry){off,kn,k};t->index_count++;computed=checksum_extend(checksum_extend(computed,x,12),k,kn);pos+=kn;
    }
    if(pos!=bo||full_pread(fd,t->bloom,bl,bo)||checksum_extend(computed,t->bloom,bl)!=crc)goto fail;
    /* Validate data CRCs, ordering and index/Bloom correspondence at open. */
    unsigned char prev[DB_KEY_MAX];size_t pn=0;uint64_t off=SH;
    for(uint64_t i=0;i<count;i++){
        uint64_t before=off;db_record r;unsigned char*p=NULL;
        if(record_read(t,&off,&r,&p)!=1)goto fail;
        int bad=(pn&&key_compare(prev,pn,r.key,r.kn)>=0)||!bloom_maybe(t->bloom,bl,r.key,r.kn)||r.seq<=clear;
        if(i%BLOCK==0){index_entry*x=&t->index[i/BLOCK];bad|=x->offset!=before||key_compare(x->key,x->len,r.key,r.kn)!=0;}
        memcpy(prev,r.key,r.kn);pn=r.kn;free(p);if(bad)goto fail;
    }
    if(off!=io)goto fail;
    *out=t;return 0;
fail:sstable_close(t);return -1;
}
int sstable_get(sstable*t,const void*k,size_t kn,db_record*out,unsigned char**owned){
    *owned=NULL;if(!t||!t->count||!bloom_maybe(t->bloom,t->bloom_len,k,kn))return 0;
    uint32_t low=0,hi=t->index_count;
    while(low<hi){uint32_t mid=low+(hi-low)/2;index_entry*x=&t->index[mid];if(key_compare(x->key,x->len,k,kn)<=0)low=mid+1;else hi=mid;}
    if(!low)return 0;
    uint64_t off=t->index[low-1].offset;
    for(unsigned j=0;j<BLOCK;j++){
        db_record r;unsigned char*p=NULL;int status=record_read(t,&off,&r,&p);if(status<=0)return status;
        int c=key_compare(r.key,r.kn,k,kn);
        if(!c){*out=r;*owned=p;return 1;}free(p);if(c>0)return 0;
    }return 0;
}
typedef struct{int fd;uint64_t off,count,seq,clear;unsigned level;unsigned char*bloom,*index;size_t bl,ilen,icap;} builder;
static int builder_start(builder*b,int dir,const char*name,uint64_t estimate,uint64_t seq,uint64_t clear,unsigned level){
    *b=(builder){.fd=-1,.off=SH,.seq=seq,.clear=clear,.level=level};
    b->bl=estimate>BLOOM_MAX/2?BLOOM_MAX:(size_t)estimate*2+128;if(b->bl>BLOOM_MAX)b->bl=BLOOM_MAX;
    b->bloom=calloc(b->bl,1);if(!b->bloom)return -1;
    b->fd=openat(dir,name,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);if(b->fd<0)return -1;
    unsigned char zero[SH]={0};return full_write(b->fd,zero,SH);
}
static void builder_destroy(builder*b){if(b->fd>=0)close(b->fd);free(b->bloom);free(b->index);}
static int add_index(builder*b,db_record r){
    size_t n=12+r.kn;if(n>SIZE_MAX-b->ilen)return -1;
    if(b->ilen+n>b->icap){size_t cap=b->icap?b->icap:4096;while(cap<b->ilen+n){if(cap>SIZE_MAX/2)return -1;cap*=2;}unsigned char*p=realloc(b->index,cap);if(!p)return -1;b->index=p;b->icap=cap;}
    db_write_u64(b->index+b->ilen,b->off);db_write_u32(b->index+b->ilen+8,r.kn);memcpy(b->index+b->ilen+12,r.key,r.kn);b->ilen+=n;return 0;
}
static int builder_add(builder*b,db_record r){
    if(b->count%BLOCK==0&&add_index(b,r))return -1;
    bloom_add(b->bloom,b->bl,r.key,r.kn);unsigned char h[RH]={0};
    db_write_u32(h,r.kn);db_write_u32(h+4,r.vn);db_write_u64(h+8,r.seq);db_write_u32(h+16,(uint32_t)r.tombstone);
    db_write_u32(h+20,checksum_extend(checksum_extend(checksum_extend(0,h,20),r.key,r.kn),r.value,r.vn));
    if(full_write(b->fd,h,RH)||full_write(b->fd,r.key,r.kn)||full_write(b->fd,r.value,r.vn))return -1;
    b->off+=RH+r.kn+r.vn;b->count++;return 0;
}
static int builder_end(builder*b){
    unsigned char footer[SF]={0},h[SH]={0};
    if((b->count+BLOCK-1)/BLOCK>UINT32_MAX)return -1;
    memcpy(footer,"DKVEND1",8);db_write_u64(footer+8,b->off);db_write_u64(footer+16,b->off+b->ilen);db_write_u32(footer+24,(uint32_t)b->bl);db_write_u32(footer+28,(uint32_t)((b->count+BLOCK-1)/BLOCK));
    db_write_u32(footer+32,checksum_extend(checksum_extend(0,b->index,b->ilen),b->bloom,b->bl));db_write_u32(footer+36,checksum_extend(0,footer,36));
    memcpy(h,"DKVSST1",8);db_write_u32(h+8,1);db_write_u32(h+12,b->level);db_write_u64(h+16,b->count);db_write_u64(h+24,b->seq);db_write_u64(h+32,b->clear);db_write_u32(h+40,checksum_extend(0,h,40));
    if(full_write(b->fd,b->index,b->ilen)||full_write(b->fd,b->bloom,b->bl)||full_write(b->fd,footer,SF)||lseek(b->fd,0,SEEK_SET)<0||full_write(b->fd,h,SH)||db_sync_data(b->fd))return -1;
    return 0;
}
int sstable_write_l0(int dir,const char*name,memtable*m){
    builder b;int rc=builder_start(&b,dir,name,memtable_count(m),memtable_seq(m),memtable_clear_seq(m),0);
    if(!rc)for(const mem_node*n=memtable_first(m);n;n=memtable_next(n))if(builder_add(&b,*memtable_record(n))){rc=-1;break;}
    if(!rc)rc=builder_end(&b);
    builder_destroy(&b);return rc;
}
int sstable_merge(int dir,const char*name,sstable*base,sstable*newer){
    if(!newer)return -1;
    if(newer->clear)base=NULL;
    builder b;int rc=builder_start(&b,dir,name,sstable_count(base)+newer->count,newer->seq,0,1);
    sst_iter a,z;sst_iter_init(&a,base);sst_iter_init(&z,newer);
    int ac=sst_iter_next(&a),zc=sst_iter_next(&z);
    while(!rc&&(ac>0||zc>0)){
        if(ac<0||zc<0){rc=-1;break;}
        int cmp=ac&&zc?key_compare(a.record.key,a.record.kn,z.record.key,z.record.kn):(ac?-1:1);
        db_record r=cmp<0?a.record:z.record;
        if(!r.tombstone&&builder_add(&b,r)){rc=-1;break;}
        if(cmp<=0)ac=sst_iter_next(&a);
        if(cmp>=0)zc=sst_iter_next(&z);
    }
    if(ac<0||zc<0)rc=-1;
    if(!rc)rc=builder_end(&b);
    sst_iter_destroy(&a);sst_iter_destroy(&z);builder_destroy(&b);return rc;
}
