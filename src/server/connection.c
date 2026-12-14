#include "connection.h"
#include "network.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>
uint64_t monotonic_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;}
connection *connection_create(int fd){connection*c=calloc(1,sizeof(*c));if(c){c->fd=fd;c->last_ms=monotonic_ms();}return c;}
static void reset(connection*c){
    free(c->key);free(c->value);free(c->response.data);free(c->contiguous);
    c->key=c->value=c->response.data=c->contiguous=NULL;c->response.len=0;
    c->parsed=c->writing=0;c->header_used=c->body_used=c->sent=0;
}
void connection_destroy(connection*c){reset(c);close(c->fd);free(c);}
static int retryable(void){return errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR;}
static int write_response(connection*c){
    size_t total=DB_HEADER+c->response.len;ssize_t n;
    if(c->contiguous)n=send(c->fd,c->contiguous+c->sent,total-c->sent,DB_SEND_FLAGS);
    else{
        struct iovec io[2];int count=0;
        if(c->sent<DB_HEADER){io[count++]=(struct iovec){c->reply_header+c->sent,DB_HEADER-c->sent};if(c->response.len)io[count++]=(struct iovec){c->response.data,c->response.len};}
        else io[count++]=(struct iovec){c->response.data+(c->sent-DB_HEADER),total-c->sent};
        n=writev(c->fd,io,count); /* SIGPIPE blocked in server */
    }
    if(n<0)return retryable()?0:-1;
    if(!n)return -1;
    c->sent+=(size_t)n;c->last_ms=monotonic_ms();if(c->sent==total)reset(c);
    return 0;
}
int connection_event(connection*c,db_context*ctx,int contiguous){
    if(c->writing)return write_response(c);
    if(c->header_used<DB_HEADER){
        ssize_t n=recv(c->fd,c->header+c->header_used,DB_HEADER-c->header_used,0);
        if(n<0)return retryable()?0:-1;
        if(!n)return -1;
        c->header_used+=(size_t)n;c->last_ms=monotonic_ms();
        if(c->header_used<DB_HEADER)return 0;
    }
    if(!c->parsed){
        if(db_decode(c->header,&c->request,0))return -1;
        size_t kn=c->request.key_len,vn=c->request.value_len;
        if(kn&&!(c->key=malloc(kn)))return -1;
        if(vn&&!(c->value=malloc(vn)))return -1;
        c->parsed=1;
    }
    size_t kn=c->request.key_len,vn=c->request.value_len,total=kn+vn;
    if(c->body_used<total){
        struct iovec io[2];int count=0;
        if(c->body_used<kn){io[count++]=(struct iovec){c->key+c->body_used,kn-c->body_used};if(vn)io[count++]=(struct iovec){c->value,vn};}
        else io[count++]=(struct iovec){c->value+(c->body_used-kn),total-c->body_used};
        ssize_t n=readv(c->fd,io,count);
        if(n<0)return retryable()?0:-1;
        if(!n)return -1;
        c->body_used+=(size_t)n;c->last_ms=monotonic_ms();if(c->body_used<total)return 0;
    }
    db_status status=db_execute(ctx,c->request,c->key,c->value,&c->response);
    db_encode(c->reply_header,(db_header){(uint8_t)status,0,(uint32_t)c->response.len});
    if(contiguous){
        c->contiguous=malloc(DB_HEADER+c->response.len);if(!c->contiguous)return -1;
        memcpy(c->contiguous,c->reply_header,DB_HEADER);if(c->response.len)memcpy(c->contiguous+DB_HEADER,c->response.data,c->response.len);
    }
    c->writing=1;return write_response(c);
}
