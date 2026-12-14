#include "thread_pool.h"
#include "connection.h"
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#define QUEUE_CAP 1024
#define CONN_CAP 4096
typedef struct {
    pthread_t thread;pthread_mutex_t mutex;int epoll,wake;
    int queue[QUEUE_CAP];size_t head,length,active;
    atomic_bool stop;connection*connections;db_context*ctx;db_config config;
} worker;
struct worker_pool{worker*items;unsigned count,next;};
static void close_connection(worker*w,connection*c){
    epoll_ctl(w->epoll,EPOLL_CTL_DEL,c->fd,NULL);
    if(c->prev)c->prev->next=c->next;else w->connections=c->next;
    if(c->next)c->next->prev=c->prev;
    w->active--;atomic_fetch_sub(&w->ctx->connections,1);connection_destroy(c);
}
static void add_connection(worker*w,int fd){
    if(w->active>=CONN_CAP){close(fd);return;}
    connection*c=connection_create(fd);
    if(!c){close(fd);return;}
    struct epoll_event ev={.events=EPOLLIN,.data.ptr=c};
    if(epoll_ctl(w->epoll,EPOLL_CTL_ADD,fd,&ev)){connection_destroy(c);return;}
    c->next=w->connections;if(c->next)c->next->prev=c;w->connections=c;w->active++;
    atomic_fetch_add(&w->ctx->connections,1);
}
static void drain(worker*w,int accept){
    uint64_t x;while(read(w->wake,&x,sizeof(x))>0){}
    for(;;){
        pthread_mutex_lock(&w->mutex);
        if(!w->length){pthread_mutex_unlock(&w->mutex);break;}
        int fd=w->queue[w->head];w->head=(w->head+1)%QUEUE_CAP;w->length--;
        pthread_mutex_unlock(&w->mutex);if(accept)add_connection(w,fd);else close(fd);
    }
}
static void*run(void*arg){
    worker*w=arg;struct epoll_event events[128];uint64_t last=monotonic_ms();
    while(!atomic_load(&w->stop)){
        int n=epoll_wait(w->epoll,events,128,1000);
        if(n<0){if(errno==EINTR)continue;break;}
        for(int i=0;i<n;i++){
            if(!events[i].data.ptr){drain(w,!atomic_load(&w->stop));continue;}
            connection*c=events[i].data.ptr;
            if(events[i].events&(EPOLLERR|EPOLLHUP)){close_connection(w,c);continue;}
            int was=c->writing;
            if(connection_event(c,w->ctx,w->config.contiguous_io)<0){close_connection(w,c);continue;}
            if(was!=c->writing){struct epoll_event ev={.events=c->writing?EPOLLOUT:EPOLLIN,.data.ptr=c};if(epoll_ctl(w->epoll,EPOLL_CTL_MOD,c->fd,&ev))close_connection(w,c);}
        }
        uint64_t now=monotonic_ms();if(now-last>=1000){
            for(connection*c=w->connections,*next;c;c=next){next=c->next;if(now-c->last_ms>(uint64_t)w->config.idle_timeout_seconds*1000)close_connection(w,c);}
            last=now;
        }
    }
    atomic_store(&w->stop,1);drain(w,0);while(w->connections)close_connection(w,w->connections);return NULL;
}
static void wake(worker*w){uint64_t one=1;ssize_t n;do{n=write(w->wake,&one,sizeof(one));}while(n<0&&errno==EINTR);}
static int start(worker*w,const db_config*c,db_context*ctx){
    w->ctx=ctx;w->config=*c;atomic_init(&w->stop,0);
    if(pthread_mutex_init(&w->mutex,NULL))return -1;
    w->epoll=epoll_create1(EPOLL_CLOEXEC);w->wake=eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC);
    struct epoll_event ev={.events=EPOLLIN,.data.ptr=NULL};
    if(w->epoll<0||w->wake<0||epoll_ctl(w->epoll,EPOLL_CTL_ADD,w->wake,&ev)||pthread_create(&w->thread,NULL,run,w)){
        if(w->epoll>=0)close(w->epoll);
        if(w->wake>=0)close(w->wake);
        pthread_mutex_destroy(&w->mutex);return -1;
    }
    return 0;
}
worker_pool*workers_start(const db_config*c,db_context*ctx){
    worker_pool*p=calloc(1,sizeof(*p));if(!p)return NULL;
    p->items=calloc(c->worker_threads,sizeof(worker));if(!p->items){free(p);return NULL;}
    for(;p->count<c->worker_threads;p->count++)if(start(&p->items[p->count],c,ctx)){workers_stop(p);return NULL;}
    return p;
}
int workers_dispatch(worker_pool*p,int fd){
    for(unsigned i=0;i<p->count;i++){
        worker*w=&p->items[p->next++%p->count];
        pthread_mutex_lock(&w->mutex);
        if(w->length<QUEUE_CAP&&!atomic_load(&w->stop)){
            w->queue[(w->head+w->length)%QUEUE_CAP]=fd;w->length++;
            pthread_mutex_unlock(&w->mutex);wake(w);return 0;
        }
        pthread_mutex_unlock(&w->mutex);
    }
    return -1;
}
void workers_stop(worker_pool*p){
    if(!p)return;
    for(unsigned i=0;i<p->count;i++){atomic_store(&p->items[i].stop,1);wake(&p->items[i]);}
    for(unsigned i=0;i<p->count;i++){worker*w=&p->items[i];pthread_join(w->thread,NULL);close(w->epoll);close(w->wake);pthread_mutex_destroy(&w->mutex);}
    free(p->items);free(p);
}
