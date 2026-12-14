#include "thread_pool.h"
#include "connection.h"
#include "network.h"
#include "db_platform.h"
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#if DB_LINUX_IO
#include <sys/epoll.h>
#include <sys/eventfd.h>
#else
#include <poll.h>
#endif
#include <unistd.h>
#define QUEUE_CAP 1024
#define CONN_CAP 4096
typedef struct {
    pthread_t thread;pthread_mutex_t mutex;
#if DB_LINUX_IO
    int epoll,wake;
#else
    int wake_read,wake_write;
#endif
    int queue[QUEUE_CAP];size_t head,length,active;
    atomic_bool stop;connection*connections;db_context*ctx;db_config config;
} worker;
struct worker_pool{worker*items;unsigned count,next;};
static void close_connection(worker*w,connection*c){
#if DB_LINUX_IO
    epoll_ctl(w->epoll,EPOLL_CTL_DEL,c->fd,NULL);
#endif
    if(c->prev)c->prev->next=c->next;else w->connections=c->next;
    if(c->next)c->next->prev=c->prev;
    w->active--;atomic_fetch_sub(&w->ctx->connections,1);connection_destroy(c);
}
static void add_connection(worker*w,int fd){
    if(w->active>=CONN_CAP){close(fd);return;}
    connection*c=connection_create(fd);
    if(!c){close(fd);return;}
#if DB_LINUX_IO
    struct epoll_event ev={.events=EPOLLIN,.data.ptr=c};
    if(epoll_ctl(w->epoll,EPOLL_CTL_ADD,fd,&ev)){connection_destroy(c);return;}
#endif
    c->next=w->connections;if(c->next)c->next->prev=c;w->connections=c;w->active++;
    atomic_fetch_add(&w->ctx->connections,1);
}
static void drain(worker*w,int accept){
#if DB_LINUX_IO
    uint64_t x;while(read(w->wake,&x,sizeof(x))>0){}
#else
    unsigned char bytes[256];while(read(w->wake_read,bytes,sizeof(bytes))>0){}
#endif
    for(;;){
        pthread_mutex_lock(&w->mutex);
        if(!w->length){pthread_mutex_unlock(&w->mutex);break;}
        int fd=w->queue[w->head];w->head=(w->head+1)%QUEUE_CAP;w->length--;
        pthread_mutex_unlock(&w->mutex);if(accept)add_connection(w,fd);else close(fd);
    }
}
static void*run(void*arg){
    worker*w=arg;uint64_t last=monotonic_ms();
#if DB_LINUX_IO
    struct epoll_event events[128];
#else
    /* Rebuild the readiness snapshot from worker-owned connections. No other
     * thread may free these pointers; the wake pipe only adds new entries. */
    struct pollfd fds[CONN_CAP+1];
    connection*owners[CONN_CAP+1];
#endif
    while(!atomic_load(&w->stop)){
#if DB_LINUX_IO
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
#else
        size_t count=1;
        fds[0]=(struct pollfd){w->wake_read,POLLIN,0};owners[0]=NULL;
        for(connection*c=w->connections;c;c=c->next){
            fds[count]=(struct pollfd){c->fd,c->writing?POLLOUT:POLLIN,0};
            owners[count++]=c;
        }
        int n=poll(fds,(nfds_t)count,1000);
        if(n<0){if(errno==EINTR)continue;break;}
        if(fds[0].revents)drain(w,!atomic_load(&w->stop));
        for(size_t i=1;i<count;i++){
            short events=fds[i].revents;if(!events)continue;
            connection*c=owners[i];
            if(events&(POLLERR|POLLNVAL)){close_connection(w,c);continue;}
            /* A half-closed peer may still have a complete request queued.
             * Process readable/writable data before treating HUP as EOF. */
            if(events&(POLLIN|POLLOUT)){
                if(connection_event(c,w->ctx,w->config.contiguous_io)<0)close_connection(w,c);
            }else if(events&POLLHUP)close_connection(w,c);
        }
#endif
        uint64_t now=monotonic_ms();if(now-last>=1000){
            for(connection*c=w->connections,*next;c;c=next){next=c->next;if(now-c->last_ms>(uint64_t)w->config.idle_timeout_seconds*1000)close_connection(w,c);}
            last=now;
        }
    }
    atomic_store(&w->stop,1);drain(w,0);while(w->connections)close_connection(w,w->connections);return NULL;
}
static void wake(worker*w){
#if DB_LINUX_IO
    uint64_t one=1;int fd=w->wake;
#else
    unsigned char one=1;int fd=w->wake_write;
#endif
    ssize_t n;do{n=write(fd,&one,sizeof(one));}while(n<0&&errno==EINTR);
    /* EAGAIN means a wake notification is already pending. */
}
static void close_wake(worker*w){
#if DB_LINUX_IO
    if(w->epoll>=0)close(w->epoll);
    if(w->wake>=0)close(w->wake);
#else
    if(w->wake_read>=0)close(w->wake_read);
    if(w->wake_write>=0)close(w->wake_write);
#endif
}
static int start(worker*w,const db_config*c,db_context*ctx){
    w->ctx=ctx;w->config=*c;atomic_init(&w->stop,0);
    if(pthread_mutex_init(&w->mutex,NULL))return -1;
#if DB_LINUX_IO
    w->epoll=epoll_create1(EPOLL_CLOEXEC);w->wake=eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC);
    struct epoll_event ev={.events=EPOLLIN,.data.ptr=NULL};
    if(w->epoll<0||w->wake<0||epoll_ctl(w->epoll,EPOLL_CTL_ADD,w->wake,&ev))goto bad;
#else
    w->wake_read=w->wake_write=-1;
    int pipes[2];if(pipe(pipes))goto bad;
    w->wake_read=pipes[0];w->wake_write=pipes[1];
    if(db_nonblocking_cloexec(w->wake_read)||db_nonblocking_cloexec(w->wake_write))goto bad;
#endif
    if(pthread_create(&w->thread,NULL,run,w))goto bad;
    return 0;
bad:
    close_wake(w);pthread_mutex_destroy(&w->mutex);return -1;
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
    for(unsigned i=0;i<p->count;i++){worker*w=&p->items[i];pthread_join(w->thread,NULL);close_wake(w);pthread_mutex_destroy(&w->mutex);}
    free(p->items);free(p);
}
