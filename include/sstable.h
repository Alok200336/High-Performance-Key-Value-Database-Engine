#ifndef DB_SSTABLE_H
#define DB_SSTABLE_H
#include "memtable.h"
typedef struct sstable sstable;
typedef struct { sstable *table; uint64_t offset; db_record record; unsigned char *owned; } sst_iter;
int sstable_open(int dir,const char*name,sstable**out); /* 0 found, 1 absent, -1 corrupt/error */
void sstable_close(sstable*t);
uint64_t sstable_seq(sstable*t);
uint64_t sstable_count(sstable*t);
uint64_t sstable_clear_seq(sstable*t);
/* Returns 1 found (including tombstone), 0 missing, -1 error; caller frees owned. */
int sstable_get(sstable*t,const void*k,size_t kn,db_record*out,unsigned char**owned);
void sst_iter_init(sst_iter*i,sstable*t);
int sst_iter_next(sst_iter*i);
void sst_iter_destroy(sst_iter*i);
int sstable_write_l0(int dir,const char*name,memtable*m);
int sstable_merge(int dir,const char*name,sstable*base,sstable*newer);
#endif
