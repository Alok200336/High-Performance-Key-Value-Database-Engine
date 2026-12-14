#ifndef DB_CONNECTION_H
#define DB_CONNECTION_H
#include "server.h"
#include <stdint.h>
typedef struct connection {
    struct connection *prev,*next;
    int fd; unsigned char header[DB_HEADER],reply_header[DB_HEADER];
    db_header request; size_t header_used,body_used,sent;
    unsigned char *key,*value,*contiguous;
    db_blob response;
    int parsed,writing; uint64_t last_ms;
} connection;
uint64_t monotonic_ms(void);
connection *connection_create(int fd);
void connection_destroy(connection *c);
/* Returns -1 for close, 0 to keep; c->writing determines next readiness interest. */
int connection_event(connection *c,db_context *ctx,int contiguous);
#endif
