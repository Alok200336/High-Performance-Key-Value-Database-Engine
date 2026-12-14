#include "network.h"
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
static int address(struct sockaddr_in *a,const char *host,unsigned port){
    *a=(struct sockaddr_in){.sin_family=AF_INET,.sin_port=htons((uint16_t)port)};
    return inet_pton(AF_INET,host,&a->sin_addr)==1?0:-1;
}
int tcp_nodelay(int fd){int one=1;return setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one));}
int tcp_listen(const char*host,unsigned port){
    struct sockaddr_in a;if(address(&a,host,port))return -1;
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);if(fd<0)return -1;
    int one=1;
    if(setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one))||bind(fd,(struct sockaddr*)&a,sizeof(a))||listen(fd,4096)){close(fd);return -1;}
    return fd;
}
int tcp_connect(const char*host,unsigned port){
    struct sockaddr_in a;if(address(&a,host,port))return -1;
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0);if(fd<0)return -1;
    if(connect(fd,(struct sockaddr*)&a,sizeof(a))||tcp_nodelay(fd)){close(fd);return -1;}
    return fd;
}
