#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <errno.h>
#include <netdb.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

/* Observe each call before forwarding it, including calls that fail in libc. */
static _Atomic unsigned long calls;
static int resolve(const char *name, void *out, size_t size) {
    int saved = errno;
    atomic_fetch_add_explicit(&calls, 1, memory_order_relaxed);
    void *symbol = dlsym(RTLD_NEXT, name);
    if (!symbol || size != sizeof symbol) {
        errno = ENOSYS;
        return 0;
    }
    memcpy(out, &symbol, size);
    errno = saved;
    return 1;
}
int socket(int domain, int type, int protocol) {
    int (*next)(int, int, int);
    return resolve("socket", &next, sizeof next) ? next(domain, type, protocol) : -1;
}
int connect(int fd, const struct sockaddr *address, socklen_t length) {
    int (*next)(int, const struct sockaddr *, socklen_t);
    return resolve("connect", &next, sizeof next) ? next(fd, address, length) : -1;
}
ssize_t sendto(int fd, const void *data, size_t n, int flags, const struct sockaddr *address,
               socklen_t length) {
    ssize_t (*next)(int, const void *, size_t, int, const struct sockaddr *, socklen_t);
    return resolve("sendto", &next, sizeof next) ? next(fd, data, n, flags, address, length) : -1;
}
ssize_t sendmsg(int fd, const struct msghdr *message, int flags) {
    ssize_t (*next)(int, const struct msghdr *, int);
    return resolve("sendmsg", &next, sizeof next) ? next(fd, message, flags) : -1;
}
int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints,
                struct addrinfo **result) {
    int (*next)(const char *, const char *, const struct addrinfo *, struct addrinfo **);
    return resolve("getaddrinfo", &next, sizeof next) ? next(node, service, hints, result)
                                                      : EAI_SYSTEM;
}
__attribute__((destructor)) static void write_count(void) {
    const char *path = getenv("NET_SHIM_OUT");
    if (!path)
        return;
    FILE *file = fopen(path, "w");
    if (file) {
        fprintf(file, "%lu\n", atomic_load_explicit(&calls, memory_order_relaxed));
        fclose(file);
    }
}
