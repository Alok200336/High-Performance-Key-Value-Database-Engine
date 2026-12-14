#ifndef DB_ALLOCATOR_H
#define DB_ALLOCATOR_H
#include <pthread.h>
#include <stddef.h>
typedef struct pool_slab pool_slab;
typedef struct {
    pthread_mutex_t lock; pool_slab *slabs; void *free_list;
    size_t object_size, stride, per_slab, reserved, live, peak, allocations;
} db_pool;
typedef struct { size_t object_size,stride,reserved,live,peak,allocations; } pool_stats;
/* Returned memory is max_align_t aligned. Caller must free each live object once
 * to its originating pool; destroy only after all users stop. */
int pool_init(db_pool *p, size_t object_size, size_t per_slab);
void *pool_alloc(db_pool *p);
void pool_free(db_pool *p, void *ptr);
pool_stats pool_get_stats(db_pool *p);
void pool_destroy(db_pool *p);
typedef struct arena_chunk arena_chunk;
typedef struct { arena_chunk *head; size_t chunk_size; } db_arena;
void arena_init(db_arena *a, size_t chunk_size);
void *arena_alloc(db_arena *a, size_t bytes);
void arena_destroy(db_arena *a);
#endif
