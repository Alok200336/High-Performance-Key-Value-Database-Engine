#ifndef DB_COMMANDS_H
#define DB_COMMANDS_H
#include "hash_table.h"
#include "lsm_tree.h"
#include "cluster.h"
#include <stdatomic.h>
typedef struct { db_table *table; lsm_tree *lsm; db_cluster *cluster; atomic_uint_fast64_t requests,errors,connections; } db_context;
db_status db_execute(db_context *ctx,db_header request,const unsigned char *key,const unsigned char *value,db_blob *response);
#endif
