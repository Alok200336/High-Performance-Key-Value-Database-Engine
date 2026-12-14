#ifndef DB_COMMANDS_H
#define DB_COMMANDS_H
#include "hash_table.h"
#include <stdatomic.h>
typedef struct { db_table *table; atomic_uint_fast64_t requests,errors,connections; } db_context;
db_status db_execute(db_context *ctx,db_header request,const unsigned char *key,const unsigned char *value,db_blob *response);
#endif
