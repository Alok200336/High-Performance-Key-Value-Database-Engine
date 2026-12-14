#ifndef DB_HASH_TABLE_H
#define DB_HASH_TABLE_H
#include "protocol.h"
#include "allocator.h"
typedef struct db_table db_table;
db_table *db_table_create(void);
void db_table_destroy(db_table *t);
db_status db_put(db_table *t,const void *key,size_t klen,const void *value,size_t vlen);
db_status db_get(db_table *t,const void *key,size_t klen,db_blob *out);
db_status db_delete(db_table *t,const void *key,size_t klen);
int db_exists(db_table *t,const void *key,size_t klen);
size_t db_count(db_table *t);
void db_flush(db_table *t);
db_status db_scan(db_table *t,const void *start,size_t slen,const void *end,size_t elen,db_blob *out);
pool_stats db_table_pool_stats(db_table *t);
#endif
