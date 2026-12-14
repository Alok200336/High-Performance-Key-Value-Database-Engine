#ifndef DB_THREAD_POOL_H
#define DB_THREAD_POOL_H
#include "server.h"
typedef struct worker_pool worker_pool;
worker_pool *workers_start(const db_config *config,db_context *context);
int workers_dispatch(worker_pool *p,int fd);
void workers_stop(worker_pool *p);
#endif
