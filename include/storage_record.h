#ifndef DB_STORAGE_RECORD_H
#define DB_STORAGE_RECORD_H
#include "protocol.h"
#include <stdint.h>
typedef struct { const unsigned char *key,*value; uint32_t kn,vn; uint64_t seq; int tombstone; } db_record;
int key_compare(const void *a,size_t an,const void *b,size_t bn);
uint64_t db_read_u64(const unsigned char *p);
void db_write_u64(unsigned char *p,uint64_t n);
uint32_t checksum_extend(uint32_t crc,const void *p,size_t n);
int full_write(int fd,const void *p,size_t n);
int full_pread(int fd,void *p,size_t n,uint64_t offset);
#endif
