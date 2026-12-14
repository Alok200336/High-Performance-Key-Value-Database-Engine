#ifndef DB_PROTOCOL_H
#define DB_PROTOCOL_H
#include <stddef.h>
#include <stdint.h>
enum { DB_HEADER=16, DB_KEY_MAX=1024, DB_VALUE_MAX=65536, DB_BODY_MAX=1048576 };
typedef enum { PUT=1, GET, DELETE, SCAN, EXISTS, COUNT, FLUSH, PING, INFO, STATS, SAVE, REPLICATE, REPL_FETCH, ROUTE } db_op;
typedef enum { DB_OK=0, DB_NOT_FOUND, DB_BAD_REQUEST, DB_INTERNAL, DB_LIMIT, DB_UNSUPPORTED, DB_READ_ONLY } db_status;
typedef struct { uint8_t code; uint32_t key_len, value_len; } db_header;
typedef struct { unsigned char *data; size_t len; } db_blob;
void db_encode(unsigned char out[DB_HEADER], db_header h);
int db_decode(const unsigned char in[DB_HEADER], db_header *h, int response);
int db_validate_request(db_header h);
uint32_t db_read_u32(const unsigned char *p);
void db_write_u32(unsigned char *p, uint32_t n);
const char *db_status_name(db_status s);
#endif
