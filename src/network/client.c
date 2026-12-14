#include "protocol.h"
#include "network.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
static int send_all(int fd,const void*p,size_t len){
    const unsigned char*b=p;while(len){ssize_t n=send(fd,b,len,DB_SEND_FLAGS);if(n<0&&errno==EINTR)continue;if(n<=0)return -1;b+=n;len-=(size_t)n;}return 0;
}
static int read_all(int fd,void*p,size_t len){
    unsigned char*b=p;while(len){ssize_t n=recv(fd,b,len,0);if(n<0&&errno==EINTR)continue;if(n<=0)return -1;b+=n;len-=(size_t)n;}return 0;
}
static int operation(const char*s){
    const char*ops[]={"PUT","GET","DELETE","SCAN","EXISTS","COUNT","FLUSH","PING","INFO","STATS","SAVE","REPLICATE","ROUTE"};
    for(int i=0;i<13;i++)if(!strcasecmp(s,ops[i]))return i==12?ROUTE:i+1;
    return 0;
}
static void display(const unsigned char*p,size_t n){
    for(size_t i=0;i<n;i++){if(isprint(p[i])||p[i]=='\n'||p[i]=='\t')putchar(p[i]);else printf("\\x%02x",p[i]);}
}
static int request(int fd,int op,const char*k,const char*v){
    size_t kn=k?strlen(k):0,vn=v?strlen(v):0;
    if(kn>DB_KEY_MAX||vn>DB_VALUE_MAX||!db_validate_request((db_header){(uint8_t)op,(uint32_t)kn,(uint32_t)vn})){puts("BAD_REQUEST");return 0;}
    unsigned char wire[DB_HEADER];db_encode(wire,(db_header){(uint8_t)op,(uint32_t)kn,(uint32_t)vn});
    if(send_all(fd,wire,sizeof(wire))||send_all(fd,k,kn)||send_all(fd,v,vn)||read_all(fd,wire,sizeof(wire)))return -1;
    db_header h;if(db_decode(wire,&h,1))return -1;
    unsigned char*b=malloc(h.value_len?h.value_len:1);if(!b)return -1;
    if(read_all(fd,b,h.value_len)){free(b);return -1;}
    if(h.code!=DB_OK)puts(db_status_name((db_status)h.code));
    else if(op==SCAN){
        size_t i=0;while(i<h.value_len){
            if(h.value_len-i<8){free(b);return -1;}
            size_t a=db_read_u32(b+i),z=db_read_u32(b+i+4);i+=8;
            if(a>h.value_len-i||z>h.value_len-i-a){free(b);return -1;}
            display(b+i,a);printf("\t");display(b+i+a,z);puts("");i+=a+z;
        }
        if(!h.value_len)puts("(empty)");
    }else if(h.value_len){display(b,h.value_len);if(b[h.value_len-1]!='\n')puts("");}
    else if(op==GET)puts("(empty value)");else puts("OK");
    free(b);return 0;
}
int main(int argc,char**argv){
    const char*host=argc>1?argv[1]:"127.0.0.1";char*end=NULL;long port=argc>2?strtol(argv[2],&end,10):7001;
    if(argc>3||port<1||port>65535||(end&&*end)){fprintf(stderr,"Usage: %s [IPv4 [port]]\n",argv[0]);return 2;}
    int fd=tcp_connect(host,(unsigned)port);if(fd<0){perror("connect");return 1;}
    char*line=NULL;size_t cap=0;int result=0;
    while(1){
        if(isatty(STDIN_FILENO)){printf("db> ");fflush(stdout);}
        if(getline(&line,&cap,stdin)<0)break;
        line[strcspn(line,"\r\n")]=0;char*save=NULL;char*s=strtok_r(line," \t",&save);if(!s)continue;
        if(!strcasecmp(s,"QUIT")||!strcasecmp(s,"EXIT"))break;
        int op=operation(s);if(!op){puts("Unknown command");continue;}
        char*k=strtok_r(NULL," \t",&save);while(save && (*save==' '||*save=='\t'))save++;
        char*v=save;if(request(fd,op,k,v)){fprintf(stderr,"Connection/protocol error\n");result=1;break;}
    }
    free(line);close(fd);return result;
}
