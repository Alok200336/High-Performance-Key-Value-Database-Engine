#ifndef DB_LSM_TREE_H
#define DB_LSM_TREE_H
#include "protocol.h"
#include "storage_record.h"
typedef struct lsm_tree lsm_tree;
typedef struct { size_t count,active_bytes,immutable_bytes; uint64_t seq,persisted_seq,compactions; int failed; } lsm_stats;
lsm_tree *lsm_open(const char *directory,size_t memtable_limit);
lsm_tree *lsm_open_cluster(const char*directory,size_t limit,const char*identity,int follower);
int lsm_history_position(lsm_tree*t,uint64_t*seq,uint64_t*offset);
db_status lsm_history_fetch(lsm_tree*t,uint64_t seq,uint64_t offset,db_blob*out);
db_status lsm_apply_replication(lsm_tree*t,unsigned op,db_record r);
void lsm_close(lsm_tree*t);
db_status lsm_put(lsm_tree*t,const void*k,size_t kn,const void*v,size_t vn);
db_status lsm_get(lsm_tree*t,const void*k,size_t kn,db_blob*out);
db_status lsm_exists(lsm_tree*t,const void*k,size_t kn,int*exists);
db_status lsm_delete(lsm_tree*t,const void*k,size_t kn);
db_status lsm_clear(lsm_tree*t);
db_status lsm_scan(lsm_tree*t,const void*a,size_t an,const void*b,size_t bn,db_blob*out);
db_status lsm_count(lsm_tree*t,size_t*out);
db_status lsm_save(lsm_tree*t);
lsm_stats lsm_get_stats(lsm_tree*t);
#endif
