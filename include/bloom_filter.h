#ifndef DB_BLOOM_FILTER_H
#define DB_BLOOM_FILTER_H
#include <stddef.h>
void bloom_add(unsigned char *bits,size_t bytes,const void*key,size_t len);
int bloom_maybe(const unsigned char *bits,size_t bytes,const void*key,size_t len);
#endif
