#include "server.h"
#include <stdio.h>
#include <string.h>
int main(int argc,char**argv){
    db_config c;config_defaults(&c);
    if(argc==3&&!strcmp(argv[1],"--config")){if(config_load(&c,argv[2]))return 2;}
    else if(argc!=1){fprintf(stderr,"Usage: %s [--config FILE]\n",argv[0]);return 2;}
    return server_run(&c);
}
