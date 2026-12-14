#ifndef DB_WAL_H
#define DB_WAL_H
#include "storage_record.h"
enum { WAL_PUT=1,WAL_DELETE=2,WAL_CLEAR=3 };
/* Appends and fdatasyncs. On failure caller must fail closed. */
int wal_append(int fd,unsigned op,db_record record);
typedef int (*wal_callback)(void*ctx,unsigned op,db_record record);
/* Missing file is empty; incomplete final record is truncated and synced.
 * A complete malformed/checksum-invalid record fails closed. */
int wal_replay(int dir,const char*name,uint64_t*last,wal_callback callback,void*ctx);
int wal_decode(const unsigned char*raw,size_t size,unsigned*op,db_record*r);
int wal_fetch(int fd,uint64_t offset,uint64_t expected,db_blob*out);
int wal_open_new(int dir,const char*name);
#endif
