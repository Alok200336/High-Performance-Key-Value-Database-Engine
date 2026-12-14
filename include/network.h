#ifndef DB_NETWORK_H
#define DB_NETWORK_H
int tcp_listen(const char *host,unsigned port);
int tcp_connect(const char *host,unsigned port);
int tcp_nodelay(int fd);
#endif
