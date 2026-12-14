#include "network.h"
#include "db_platform.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
static int address(struct sockaddr_in *a,const char *host,unsigned port){
    *a=(struct sockaddr_in){.sin_family=AF_INET,.sin_port=htons((uint16_t)port)};
#ifdef __APPLE__
    a->sin_len=sizeof(*a);
#endif
    return inet_pton(AF_INET,host,&a->sin_addr)==1?0:-1;
}
int db_nonblocking_cloexec(int fd){
    int flags=fcntl(fd,F_GETFL),descriptor=fcntl(fd,F_GETFD);
    return flags<0||descriptor<0||fcntl(fd,F_SETFL,flags|O_NONBLOCK)<0||
           fcntl(fd,F_SETFD,descriptor|FD_CLOEXEC)<0?-1:0;
}
static int socket_nosigpipe(int fd){
#ifdef SO_NOSIGPIPE
    int one=1;return setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof(one));
#else
    (void)fd;return 0;
#endif
}
static int close_error(int fd){int error=errno;close(fd);errno=error;return -1;}
#if !DB_LINUX_IO
static int prepare_socket(int fd,int nonblocking){
    if(nonblocking){if(db_nonblocking_cloexec(fd))return -1;}
    else{int flags=fcntl(fd,F_GETFD);if(flags<0||fcntl(fd,F_SETFD,flags|FD_CLOEXEC)<0)return -1;}
    return socket_nosigpipe(fd);
}
#endif
int tcp_socket(int nonblocking){
#if DB_LINUX_IO
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC|(nonblocking?SOCK_NONBLOCK:0),0);
    if(fd>=0&&socket_nosigpipe(fd))return close_error(fd);
#else
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if(fd>=0&&prepare_socket(fd,nonblocking))return close_error(fd);
#endif
    return fd;
}
int tcp_accept(int listener){
#if DB_LINUX_IO
    return accept4(listener,NULL,NULL,SOCK_NONBLOCK|SOCK_CLOEXEC);
#else
    int fd=accept(listener,NULL,NULL);
    if(fd>=0&&prepare_socket(fd,1))return close_error(fd);
    return fd;
#endif
}
int tcp_nodelay(int fd){int one=1;return setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one));}
int tcp_listen(const char*host,unsigned port){
    struct sockaddr_in a;if(address(&a,host,port))return -1;
    int fd=tcp_socket(1);if(fd<0)return -1;
    int one=1;
    if(setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one))||bind(fd,(struct sockaddr*)&a,sizeof(a))||listen(fd,4096))return close_error(fd);
    return fd;
}
int tcp_connect(const char*host,unsigned port){
    struct sockaddr_in a;if(address(&a,host,port))return -1;
    int fd=tcp_socket(0);if(fd<0)return -1;
    if(connect(fd,(struct sockaddr*)&a,sizeof(a))||tcp_nodelay(fd))return close_error(fd);
    return fd;
}
