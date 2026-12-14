#include "protocol.h"
#include <string.h>
uint32_t db_read_u32(const unsigned char *p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
void db_write_u32(unsigned char *p, uint32_t n) {
    p[0]=(unsigned char)(n>>24); p[1]=(unsigned char)(n>>16); p[2]=(unsigned char)(n>>8); p[3]=(unsigned char)n;
}
void db_encode(unsigned char out[DB_HEADER], db_header h) {
    memcpy(out,"KVDB",4); out[4]=1; out[5]=h.code; out[6]=out[7]=0;
    db_write_u32(out+8,h.key_len); db_write_u32(out+12,h.value_len);
}
int db_decode(const unsigned char in[DB_HEADER], db_header *h, int response) {
    if(memcmp(in,"KVDB",4)||in[4]!=1||in[6]||in[7]) return -1;
    *h=(db_header){in[5],db_read_u32(in+8),db_read_u32(in+12)};
    if(response) return h->code>DB_READ_ONLY||h->key_len||h->value_len>DB_BODY_MAX ? -1:0;
    return h->key_len>DB_KEY_MAX||h->value_len>DB_VALUE_MAX ? -1:0;
}
int db_validate_request(db_header h) {
    switch(h.code) {
    case PUT: return h.key_len>0;
    case SCAN: return h.key_len>0 && h.value_len>0 && h.value_len<=DB_KEY_MAX;
    case REPL_FETCH: return h.key_len>0&&h.value_len==20;
    case ROUTE: case GET: case DELETE: case EXISTS: return h.key_len>0 && !h.value_len;
    case COUNT: case FLUSH: case PING: case INFO: case STATS: case SAVE: case REPLICATE:
        return !h.key_len&&!h.value_len;
    default:return 0;
    }
}
const char *db_status_name(db_status s) {
    static const char *names[]={"OK","NOT_FOUND","BAD_REQUEST","INTERNAL","LIMIT","UNSUPPORTED","READ_ONLY"};
    return (unsigned)s < sizeof(names)/sizeof(*names) ? names[s]:"UNKNOWN";
}
