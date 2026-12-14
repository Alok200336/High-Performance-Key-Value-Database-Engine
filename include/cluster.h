#ifndef DB_CLUSTER_H
#define DB_CLUSTER_H
#include "lsm_tree.h"
#define CLUSTER_MAX_NODES 16
enum { ROLE_STANDALONE,ROLE_LEADER,ROLE_FOLLOWER };
typedef struct {
    unsigned role,node_id,leader_id,leader_port,members[CLUSTER_MAX_NODES],member_count;
    char id[64],leader_host[64];
} cluster_config;
typedef struct db_cluster db_cluster;
int cluster_validate(const cluster_config*c);
db_cluster *cluster_start(const cluster_config*c,lsm_tree*t);
void cluster_stop(db_cluster*c);
int cluster_read_only(db_cluster*c);
db_status cluster_fetch(db_cluster*c,const unsigned char*k,size_t kn,const unsigned char*v,size_t vn,db_blob*out);
db_status cluster_status(db_cluster*c,db_blob*out);
db_status cluster_route(db_cluster*c,const void*k,size_t len,db_blob*out);
#endif
