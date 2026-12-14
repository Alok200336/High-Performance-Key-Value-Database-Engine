#ifndef DB_SERVER_H
#define DB_SERVER_H
#include "commands.h"
typedef struct {
    char host[64]; unsigned port,worker_threads,idle_timeout_seconds;
    int contiguous_io, persistent;
    char data_dir[512]; size_t memtable_size; cluster_config cluster;
} db_config;
void config_defaults(db_config *c);
int config_load(db_config *c,const char *path);
int server_run(const db_config *c);
#endif
