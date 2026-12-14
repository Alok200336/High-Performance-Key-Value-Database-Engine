#include "network.h"
#include "protocol.h"
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <stdatomic.h>
typedef struct { unsigned id,ops,port,workload; uint64_t *latencies; atomic_int *ready,*go,*error; } job;
enum { BPUT,BGET,BDEL,BSCAN,BMIX };
static uint64_t ns(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+(uint64_t)t.tv_nsec;}
static int send_all(int fd,const unsigned char*p,size_t n){while(n){ssize_t z=send(fd,p,n,DB_SEND_FLAGS);if(z<0&&errno==EINTR)continue;if(z<=0)return -1;p+=z;n-=(size_t)z;}return 0;}
static int read_all(int fd,unsigned char*p,size_t n){while(n){ssize_t z=recv(fd,p,n,0);if(z<0&&errno==EINTR)continue;if(z<=0)return -1;p+=z;n-=(size_t)z;}return 0;}
static int execute(int fd,int op,unsigned id,unsigned key){
    char k[32],end[32];unsigned char buf[DB_HEADER+128],body[4096];
    int kn=snprintf(k,sizeof(k),"%04u:%08u",id,key);unsigned vn=0;
    if(op==PUT){vn=64;memset(buf+DB_HEADER+kn,'v',vn);}
    else if(op==SCAN){vn=(unsigned)snprintf(end,sizeof(end),"%04u:%08u",id,key+9);memcpy(buf+DB_HEADER+kn,end,vn);}
    db_encode(buf,(db_header){(uint8_t)op,(uint32_t)kn,vn});memcpy(buf+DB_HEADER,k,(size_t)kn);
    if(send_all(fd,buf,DB_HEADER+(size_t)kn+vn)||read_all(fd,buf,DB_HEADER))return -1;
    db_header h;if(db_decode(buf,&h,1)||h.code||h.value_len>sizeof(body)||read_all(fd,body,h.value_len))return -1;
    if(op==GET&&h.value_len!=64)return -1;
    if(op==SCAN&&h.value_len!=10*(8u+(unsigned)kn+64u))return -1;
    return 0;
}
static void*run(void*p){
    job*j=p;int fd=tcp_connect("127.0.0.1",j->port);
    if(fd<0)atomic_store(j->error,1);
    if(fd>=0&&j->workload!=BPUT)for(unsigned i=0;i<j->ops+10;i++)if(execute(fd,PUT,j->id,i)){atomic_store(j->error,1);break;}
    atomic_fetch_add(j->ready,1);
    while(!atomic_load(j->go)){struct timespec t={0,100000};nanosleep(&t,NULL);}
    if(!atomic_load(j->error)){
        for(unsigned i=0;i<j->ops;i++){
            int op=PUT;unsigned key=i;
            if(j->workload==BGET)op=GET;
            else if(j->workload==BDEL)op=DELETE;
            else if(j->workload==BSCAN)op=SCAN;
            else if(j->workload==BMIX)op=(i%10<7)?GET:PUT;
            uint64_t start=ns();
            if(execute(fd,op,j->id,key)){atomic_store(j->error,1);break;}
            j->latencies[i]=ns()-start;
        }
    }
    if(fd>=0)close(fd);
    return NULL;
}
static int compare(const void*a,const void*b){uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;return (x>y)-(x<y);}
int main(int argc,char**argv){
    if(argc!=5){fprintf(stderr,"usage: %s PORT CLIENTS OPS_PER_CLIENT put|get|delete|scan|mixed\n",argv[0]);return 2;}
    long port=strtol(argv[1],NULL,10),clients=strtol(argv[2],NULL,10),ops=strtol(argv[3],NULL,10);
    if(port<1||port>65535||clients<1||clients>1024||ops<10||ops>1000000||clients*ops>10000000)return 2;
    const char*names[]={"put","get","delete","scan","mixed"};unsigned workload=0;while(workload<5&&strcmp(argv[4],names[workload]))workload++;if(workload==5)return 2;
    size_t n=(size_t)clients*(size_t)ops;uint64_t*lat=calloc(n,sizeof(*lat));job*jobs=calloc((size_t)clients,sizeof(*jobs));pthread_t*threads=calloc((size_t)clients,sizeof(*threads));
    if(!lat||!jobs||!threads){free(lat);free(jobs);free(threads);return 1;}
    atomic_int ready=0,go=0,error=0;long created=0;
    for(;created<clients;created++){
        jobs[created]=(job){(unsigned)created,(unsigned)ops,(unsigned)port,workload,lat+(size_t)created*(size_t)ops,&ready,&go,&error};
        if(pthread_create(&threads[created],NULL,run,&jobs[created])){atomic_store(&error,1);break;}
    }
    while(atomic_load(&ready)<created){struct timespec t={0,1000000};nanosleep(&t,NULL);}
    uint64_t start=ns();atomic_store(&go,1);
    for(long i=0;i<created;i++)pthread_join(threads[i],NULL);
    uint64_t elapsed=ns()-start;
    int fail=atomic_load(&error);
    if(!fail){
        qsort(lat,n,sizeof(*lat),compare);double sum=0;for(size_t i=0;i<n;i++)sum+=(double)lat[i];
        printf("{\"workload\":\"%s\",\"clients\":%ld,\"ops_per_client\":%ld,\"operations\":%zu,\"ops_sec\":%.2f,\"avg_us\":%.3f,\"p50_us\":%.3f,\"p95_us\":%.3f,\"p99_us\":%.3f,\"max_us\":%.3f}\n",argv[4],clients,ops,n,(double)n*1e9/(double)elapsed,sum/(double)n/1000.0,lat[(n*50+99)/100-1]/1000.0,lat[(n*95+99)/100-1]/1000.0,lat[(n*99+99)/100-1]/1000.0,lat[n-1]/1000.0);
    }
    free(lat);free(jobs);free(threads);return fail?1:0;
}
