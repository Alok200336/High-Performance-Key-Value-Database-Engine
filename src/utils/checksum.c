#include "storage_record.h"
#include <errno.h>
#include <string.h>
#include <unistd.h>
int key_compare(const void*a,size_t an,const void*b,size_t bn){size_t n=an<bn?an:bn;int c=memcmp(a,b,n);return c?c:(an>bn)-(an<bn);}
uint64_t db_read_u64(const unsigned char*p){return (uint64_t)db_read_u32(p)<<32|db_read_u32(p+4);}
void db_write_u64(unsigned char*p,uint64_t n){db_write_u32(p,(uint32_t)(n>>32));db_write_u32(p+4,(uint32_t)n);}
uint32_t checksum_extend(uint32_t crc,const void*p,size_t n){
    const unsigned char*b=p;crc=~crc;
    for(size_t i=0;i<n;i++){crc^=b[i];for(int k=0;k<8;k++)crc=(crc>>1)^((0u-(crc&1u))&UINT32_C(0xedb88320));}return ~crc;
}
int full_write(int fd,const void*p,size_t n){const unsigned char*b=p;while(n){ssize_t z=write(fd,b,n);if(z<0&&errno==EINTR)continue;if(z<=0)return -1;b+=z;n-=(size_t)z;}return 0;}
int full_pread(int fd,void*p,size_t n,uint64_t off){unsigned char*b=p;while(n){ssize_t z=pread(fd,b,n,(off_t)off);if(z<0&&errno==EINTR)continue;if(z<=0)return -1;b+=z;n-=(size_t)z;off+=(uint64_t)z;}return 0;}
