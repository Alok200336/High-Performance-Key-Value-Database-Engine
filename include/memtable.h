#ifndef DB_MEMTABLE_H
#define DB_MEMTABLE_H
#include "storage_record.h"
typedef struct mem_node mem_node;
typedef struct memtable memtable;
memtable *memtable_create(void);
void memtable_destroy(memtable *m);
int memtable_set(memtable *m,db_record r);
void memtable_clear(memtable *m,uint64_t seq);
const db_record *memtable_get(memtable *m,const void*k,size_t kn);
const mem_node *memtable_first(memtable *m);
const mem_node *memtable_next(const mem_node *n);
const db_record *memtable_record(const mem_node *n);
size_t memtable_bytes(memtable *m);
size_t memtable_count(memtable *m);
uint64_t memtable_seq(memtable *m);
uint64_t memtable_clear_seq(memtable *m);
#endif
