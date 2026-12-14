#include "server.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void config_defaults(db_config*c){*c=(db_config){.host="127.0.0.1",.port=7001,.worker_threads=4,.idle_timeout_seconds=60,.data_dir="./data/node1",.memtable_size=67108864,.cluster={.node_id=1,.leader_id=1,.leader_port=7001,.leader_host="127.0.0.1"}};}
static char *trim(char*s){while(isspace((unsigned char)*s))s++;char*end=s+strlen(s);while(end>s&&isspace((unsigned char)end[-1]))*--end=0;return s;}
static int number(const char*s,unsigned min,unsigned max,unsigned*out){
    char*end;errno=0;unsigned long n=strtoul(s,&end,10);
    if(errno||end==s||*end||n<min||n>max)return -1;
    *out=(unsigned)n;return 0;
}
int config_load(db_config*c,const char*path){
    FILE*f=fopen(path,"r");if(!f){perror(path);return -1;}
    char line[1024];unsigned lineno=0;int bad=0;
    while(fgets(line,sizeof(line),f)){
        lineno++;if(!strchr(line,'\n')&&!feof(f)){bad=1;break;}
        char*k=trim(line);if(!*k||*k=='#')continue;
        char*v=strchr(k,'=');if(!v){bad=1;break;}*v++=0;k=trim(k);v=trim(v);
        if(!strcmp(k,"host")){if(strlen(v)>=sizeof(c->host)||!*v){bad=1;break;}strcpy(c->host,v);}
        else if(!strcmp(k,"port"))bad=number(v,1,65535,&c->port);
        else if(!strcmp(k,"worker_threads"))bad=number(v,1,64,&c->worker_threads);
        else if(!strcmp(k,"idle_timeout_seconds"))bad=number(v,1,86400,&c->idle_timeout_seconds);
        else if(!strcmp(k,"io_mode")){if(!strcmp(v,"contiguous"))c->contiguous_io=1;else if(!strcmp(v,"vectored"))c->contiguous_io=0;else bad=1;}
        else if(!strcmp(k,"storage")){if(!strcmp(v,"lsm"))c->persistent=1;else if(!strcmp(v,"memory"))c->persistent=0;else bad=1;}
        else if(!strcmp(k,"data_dir")){if(!*v||strlen(v)>=sizeof(c->data_dir))bad=1;else strcpy(c->data_dir,v);}
        else if(!strcmp(k,"memtable_size")){unsigned n;bad=number(v,1024,1073741824,&n);if(!bad)c->memtable_size=n;}
        else if(!strcmp(k,"node_id"))bad=number(v,1,65535,&c->cluster.node_id);
        else if(!strcmp(k,"leader_id"))bad=number(v,1,65535,&c->cluster.leader_id);
        else if(!strcmp(k,"leader_port"))bad=number(v,1,65535,&c->cluster.leader_port);
        else if(!strcmp(k,"leader_host")){if(!*v||strlen(v)>=sizeof(c->cluster.leader_host))bad=1;else strcpy(c->cluster.leader_host,v);}
        else if(!strcmp(k,"cluster_id")){if(!*v||strlen(v)>=sizeof(c->cluster.id)||strspn(v,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=strlen(v))bad=1;else strcpy(c->cluster.id,v);}
        else if(!strcmp(k,"role")){if(!strcmp(v,"standalone"))c->cluster.role=ROLE_STANDALONE;else if(!strcmp(v,"leader"))c->cluster.role=ROLE_LEADER;else if(!strcmp(v,"follower"))c->cluster.role=ROLE_FOLLOWER;else bad=1;}
        else if(!strcmp(k,"cluster_nodes")){
            char*save=NULL; c->cluster.member_count=0;
            for(char*x=strtok_r(v,",",&save);x;x=strtok_r(NULL,",",&save)){
                if(c->cluster.member_count==CLUSTER_MAX_NODES||number(trim(x),1,65535,&c->cluster.members[c->cluster.member_count])){bad=1;break;}
                c->cluster.member_count++;
            }
        }
        else if(!strcmp(k,"replication_factor")){ /* reserved for sharding; all configured followers replicate */ }
        else bad=1;
        if(bad)break;
    }
    if(ferror(f)||cluster_validate(&c->cluster)||(c->cluster.role&&!c->persistent))bad=1;
    fclose(f);if(bad)fprintf(stderr,"event=config_error path=%s line=%u\n",path,lineno);
    return bad?-1:0;
}
