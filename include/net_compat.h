#ifndef NET_COMPAT_H
#define NET_COMPAT_H

#include <stdbool.h>
#include <stddef.h>

#ifdef _WIN32

#include <winsock2.h>
#include <ws2tcpip.h>

typedef SOCKET quark_sock_t;
#define QUARK_INVALID_SOCK INVALID_SOCKET
#define QUARK_SOCK_ERR     SOCKET_ERROR

bool net_compat_startup(void);
void net_compat_shutdown(void);
void net_compat_close(quark_sock_t s);
void net_compat_strerror(char *buf, size_t bufsz);

#else

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef int quark_sock_t;
#define QUARK_INVALID_SOCK (-1)
#define QUARK_SOCK_ERR     (-1)

static inline bool net_compat_startup(void) { return true; }
static inline void net_compat_shutdown(void) { }
static inline void net_compat_close(quark_sock_t s) { close(s); }
static inline void net_compat_strerror(char *buf, size_t bufsz)
{
    snprintf(buf, bufsz, "%s", strerror(errno));
}

#endif
#endif
