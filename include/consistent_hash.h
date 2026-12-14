#ifndef DB_CONSISTENT_HASH_H
#define DB_CONSISTENT_HASH_H
#include <stddef.h>
#include <stdint.h>
typedef struct hash_ring hash_ring;
hash_ring *ring_create(const unsigned*nodes,size_t count,unsigned virtual_nodes);
unsigned ring_owner(const hash_ring*r,const void*key,size_t len);
void ring_destroy(hash_ring*r);
#endif
