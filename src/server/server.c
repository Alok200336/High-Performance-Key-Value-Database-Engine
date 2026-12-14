#include "server.h"
#include "thread_pool.h"
#include "network.h"
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>
int server_run(const db_config*c){
    sigset_t mask;sigemptyset(&mask);sigaddset(&mask,SIGINT);sigaddset(&mask,SIGTERM);sigaddset(&mask,SIGPIPE);
    if(pthread_sigmask(SIG_BLOCK,&mask,NULL))return 1;
    sigdelset(&mask,SIGPIPE);
    int sig=signalfd(-1,&mask,SFD_CLOEXEC|SFD_NONBLOCK),listener=tcp_listen(c->host,c->port);
    if(sig<0||listener<0){perror("listener/signalfd");if(sig>=0)close(sig);if(listener>=0)close(listener);return 1;}
    db_context ctx={0};
    if(c->cluster.role){
        char identity[256];const cluster_config*x=&c->cluster;
        snprintf(identity,sizeof(identity),"%s/%u/%u/%u",x->id,x->node_id,x->leader_id,x->role);
        ctx.lsm=lsm_open_cluster(c->data_dir,c->memtable_size,identity,x->role==ROLE_FOLLOWER);
        if(ctx.lsm)ctx.cluster=cluster_start(x,ctx.lsm);
        if(!ctx.cluster){lsm_close(ctx.lsm);close(sig);close(listener);return 1;}
    }else if(c->persistent)ctx.lsm=lsm_open(c->data_dir,c->memtable_size);
    else ctx.table=db_table_create();
    atomic_init(&ctx.requests,0);atomic_init(&ctx.errors,0);atomic_init(&ctx.connections,0);
    if(!ctx.table&&!ctx.lsm){close(sig);close(listener);return 1;}
    worker_pool*p=workers_start(c,&ctx);
    if(!p){db_table_destroy(ctx.table);cluster_stop(ctx.cluster);lsm_close(ctx.lsm);close(sig);close(listener);return 1;}
    fprintf(stderr,"event=ready host=%s port=%u workers=%u storage=%s io=%s\n",c->host,c->port,c->worker_threads,c->persistent?"lsm":"volatile",c->contiguous_io?"contiguous":"vectored");
    struct pollfd fds[2]={{sig,POLLIN,0},{listener,POLLIN,0}};int result=0;
    for(;;){
        int n=poll(fds,2,-1);if(n<0){if(errno==EINTR)continue;perror("poll");result=1;break;}
        if(fds[0].revents)break;
        if(fds[1].revents&(POLLERR|POLLHUP|POLLNVAL)){result=1;break;}
        if(fds[1].revents&POLLIN){
            for(int i=0;i<128;i++){
                int fd=accept4(listener,NULL,NULL,SOCK_NONBLOCK|SOCK_CLOEXEC);
                if(fd<0){if(errno==EINTR)continue;if(errno!=EAGAIN&&errno!=EWOULDBLOCK){perror("accept");if(errno==EMFILE||errno==ENFILE)usleep(100000);}break;}
                if(tcp_nodelay(fd)||workers_dispatch(p,fd))close(fd);
            }
        }
    }
    close(listener);workers_stop(p);db_table_destroy(ctx.table);cluster_stop(ctx.cluster);lsm_close(ctx.lsm);close(sig);
    fprintf(stderr,"event=shutdown\n");return result;
}
