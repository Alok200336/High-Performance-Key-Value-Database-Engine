#include "server.h"
#include "thread_pool.h"
#include "network.h"
#include "db_platform.h"
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#if DB_LINUX_IO
#include <sys/signalfd.h>
#else
/* Workers inherit blocked termination signals. Only the acceptor unmasks them. */
static volatile sig_atomic_t shutdown_requested;
static void request_shutdown(int signal_number){
    (void)signal_number;shutdown_requested=1;
}
#endif
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
int server_run(const db_config*c){
    sigset_t mask;sigemptyset(&mask);sigaddset(&mask,SIGINT);sigaddset(&mask,SIGTERM);sigaddset(&mask,SIGPIPE);
    if(pthread_sigmask(SIG_BLOCK,&mask,NULL))return 1;
    sigdelset(&mask,SIGPIPE);
#if DB_LINUX_IO
    int sig=signalfd(-1,&mask,SFD_CLOEXEC|SFD_NONBLOCK);
    if(sig<0){perror("signalfd");return 1;}
#else
    int sig=-1;
    shutdown_requested=0;
    struct sigaction sa={0};sa.sa_handler=request_shutdown;sigemptyset(&sa.sa_mask);
    if(sigaction(SIGINT,&sa,NULL)||sigaction(SIGTERM,&sa,NULL)){perror("sigaction");return 1;}
#endif
    int listener=tcp_listen(c->host,c->port);
    if(listener<0){perror("listener");if(sig>=0)close(sig);return 1;}
    db_context ctx={0};
    if(c->cluster.role){
        char identity[256];const cluster_config*x=&c->cluster;
        snprintf(identity,sizeof(identity),"%s/%u/%u/%u",x->id,x->node_id,x->leader_id,x->role);
        ctx.lsm=lsm_open_cluster(c->data_dir,c->memtable_size,identity,x->role==ROLE_FOLLOWER);
        if(ctx.lsm)ctx.cluster=cluster_start(x,ctx.lsm);
        if(!ctx.cluster){lsm_close(ctx.lsm);if(sig>=0)close(sig);close(listener);return 1;}
    }else if(c->persistent)ctx.lsm=lsm_open(c->data_dir,c->memtable_size);
    else ctx.table=db_table_create();
    atomic_init(&ctx.requests,0);atomic_init(&ctx.errors,0);atomic_init(&ctx.connections,0);
    if(!ctx.table&&!ctx.lsm){if(sig>=0)close(sig);close(listener);return 1;}
    worker_pool*p=workers_start(c,&ctx);
    if(!p){db_table_destroy(ctx.table);cluster_stop(ctx.cluster);lsm_close(ctx.lsm);if(sig>=0)close(sig);close(listener);return 1;}
    int result=0;
#if !DB_LINUX_IO
    if(pthread_sigmask(SIG_UNBLOCK,&mask,NULL)){result=1;goto cleanup;}
#endif
    fprintf(stderr,"event=ready host=%s port=%u workers=%u storage=%s io=%s backend=%s\n",c->host,c->port,c->worker_threads,c->persistent?"lsm":"volatile",c->contiguous_io?"contiguous":"vectored",DB_LINUX_IO?"epoll":"poll");
    struct pollfd fds[2]={{sig,POLLIN,0},{listener,POLLIN,0}};
    for(;;){
#if !DB_LINUX_IO
        if(shutdown_requested)break;
#endif
        int n=poll(fds,2,DB_LINUX_IO?-1:250);if(n<0){if(errno==EINTR)continue;perror("poll");result=1;break;}
        if(fds[0].revents)break;
        if(fds[1].revents&(POLLERR|POLLHUP|POLLNVAL)){result=1;break;}
        if(fds[1].revents&POLLIN){
            for(int i=0;i<128;i++){
                int fd=tcp_accept(listener);
                if(fd<0){if(errno==EINTR)continue;if(errno!=EAGAIN&&errno!=EWOULDBLOCK){perror("accept");if(errno==EMFILE||errno==ENFILE){struct timespec delay={0,100000000};nanosleep(&delay,NULL);}}break;}
                if(tcp_nodelay(fd)||workers_dispatch(p,fd))close(fd);
            }
        }
    }
#if !DB_LINUX_IO
    (void)pthread_sigmask(SIG_BLOCK,&mask,NULL);
cleanup:
#endif
    close(listener);workers_stop(p);db_table_destroy(ctx.table);cluster_stop(ctx.cluster);lsm_close(ctx.lsm);if(sig>=0)close(sig);
    fprintf(stderr,"event=shutdown\n");return result;
}
