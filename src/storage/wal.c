#include "db_platform.h"
#include "wal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define WH 32u
static int valid(unsigned op,uint32_t kn,uint32_t vn){return (op==WAL_PUT&&kn&&kn<=DB_KEY_MAX&&vn<=DB_VALUE_MAX)||(op==WAL_DELETE&&kn&&kn<=DB_KEY_MAX&&!vn)||(op==WAL_CLEAR&&!kn&&!vn);}
int wal_append(int fd,unsigned op,db_record r){
    if(!valid(op,r.kn,r.vn)||!r.seq)return -1;
    size_t size=WH+(size_t)r.kn+r.vn;unsigned char*buf=calloc(1,size);if(!buf)return -1;
    memcpy(buf,"WAL1",4);buf[4]=(unsigned char)op;db_write_u32(buf+8,r.kn);db_write_u32(buf+12,r.vn);db_write_u64(buf+16,r.seq);
    if(r.kn)memcpy(buf+WH,r.key,r.kn);
    if(r.vn)memcpy(buf+WH+r.kn,r.value,r.vn);
    db_write_u32(buf+24,checksum_extend(0,buf,size));
    int result=full_write(fd,buf,size)||db_sync_data(fd);free(buf);return result?-1:0;
}
int wal_open_new(int dir,const char*name){
    int fd=openat(dir,name,O_RDWR|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW|O_APPEND,0600);
    if(fd>=0&&fsync(dir)){close(fd);return -1;}return fd;
}
int wal_replay(int dir,const char*name,uint64_t*last,wal_callback cb,void*ctx){
    int fd=openat(dir,name,O_RDWR|O_CLOEXEC|O_NOFOLLOW);if(fd<0)return errno==ENOENT?0:-1;
    struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<0){close(fd);return -1;}
    uint64_t size=(uint64_t)st.st_size,off=0;int result=0;
    while(off<size){
        unsigned char h[WH];if(size-off<WH){result=ftruncate(fd,(off_t)off)||db_sync_data(fd);break;}
        if(full_pread(fd,h,WH,off)){result=-1;break;}
        unsigned op=h[4];uint32_t kn=db_read_u32(h+8),vn=db_read_u32(h+12),crc=db_read_u32(h+24);uint64_t seq=db_read_u64(h+16);
        if(memcmp(h,"WAL1",4)||h[5]||h[6]||h[7]||db_read_u32(h+28)||!valid(op,kn,vn)||seq<=*last){result=-1;break;}
        size_t n=(size_t)kn+vn;
        if(size-off-WH<n){result=ftruncate(fd,(off_t)off)||db_sync_data(fd);break;}
        unsigned char*p=malloc(n?n:1);if(!p){result=-1;break;}
        db_write_u32(h+24,0);
        if(full_pread(fd,p,n,off+WH)||checksum_extend(checksum_extend(0,h,WH),p,n)!=crc||cb(ctx,op,(db_record){p,p+kn,kn,vn,seq,op==WAL_DELETE})){
            free(p);result=-1;break;
        }
        free(p);*last=seq;off+=WH+n;
    }
    close(fd);return result?-1:0;
}

int wal_decode(const unsigned char*raw,size_t size,unsigned*op,db_record*r){
    if(size<WH)return -1;
    unsigned char h[WH];memcpy(h,raw,WH);*op=h[4];
    uint32_t kn=db_read_u32(h+8),vn=db_read_u32(h+12),crc=db_read_u32(h+24);
    uint64_t seq=db_read_u64(h+16);
    if(memcmp(h,"WAL1",4)||h[5]||h[6]||h[7]||db_read_u32(h+28)||!valid(*op,kn,vn)||!seq||size!=WH+(size_t)kn+vn)return -1;
    db_write_u32(h+24,0);
    if(checksum_extend(checksum_extend(0,h,WH),raw+WH,size-WH)!=crc)return -1;
    *r=(db_record){raw+WH,raw+WH+kn,kn,vn,seq,*op==WAL_DELETE};return 0;
}
int wal_fetch(int fd,uint64_t offset,uint64_t expected,db_blob*out){
    *out=(db_blob){0};struct stat st;if(fstat(fd,&st)||st.st_size<0||offset>(uint64_t)st.st_size)return -1;
    uint64_t remaining=(uint64_t)st.st_size-offset;
    if(!remaining)return 0;
    unsigned char h[WH];if(remaining<WH||full_pread(fd,h,WH,offset))return -1;
    uint32_t kn=db_read_u32(h+8),vn=db_read_u32(h+12);
    if(kn>DB_KEY_MAX||vn>DB_VALUE_MAX||WH+(size_t)kn+vn>remaining)return -1;
    size_t n=WH+(size_t)kn+vn;unsigned char*p=malloc(n);if(!p)return -1;
    unsigned op;db_record r;
    if(full_pread(fd,p,n,offset)||wal_decode(p,n,&op,&r)||r.seq!=expected){free(p);return -1;}
    *out=(db_blob){p,n};return 1;
}
