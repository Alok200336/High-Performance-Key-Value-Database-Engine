#ifndef DB_NETWORK_H
#define DB_NETWORK_H
#include <sys/socket.h>
#ifdef MSG_NOSIGNAL
#define DB_SEND_FLAGS MSG_NOSIGNAL
#else
#define DB_SEND_FLAGS 0
#endif
int tcp_socket(int nonblocking);
int tcp_accept(int listener);
int tcp_listen(const char *host,unsigned port);
int tcp_connect(const char *host,unsigned port);
int tcp_nodelay(int fd);
int db_nonblocking_cloexec(int fd);
#endif
