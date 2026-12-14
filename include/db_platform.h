#ifndef DB_PLATFORM_H
#define DB_PLATFORM_H
#include <unistd.h>

/* Linux keeps the original epoll/eventfd/signalfd path. The portable path is
 * selected on macOS, or explicitly on Linux for regression testing. */
#if defined(__linux__) && !defined(DB_PORTABLE_IO)
#define DB_LINUX_IO 1
#else
#define DB_LINUX_IO 0
#endif

/* fsync is the portable file-data + metadata synchronization fallback.
 * Never ignore a synchronization error; the storage engine fails closed. */
static inline int db_sync_data(int fd){
#if DB_LINUX_IO
    return fdatasync(fd);
#else
    return fsync(fd);
#endif
}
#endif
