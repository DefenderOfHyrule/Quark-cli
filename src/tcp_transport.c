#include "tcp_transport.h"
#include "net_compat.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#else
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#define QUARK_SHUT_RDWR SD_BOTH
#else
#define QUARK_SHUT_RDWR SHUT_RDWR
#endif

struct tcp_listener {
    quark_sock_t fd;
};

struct tcp_client {
    quark_sock_t fd;
    char         remote_addr[64];
};

tcp_listener_t *tcp_listener_open(int port, char *err, size_t errlen)
{
    if (!net_compat_startup()) {
        if (err) snprintf(err, errlen, "network stack init failed");
        return NULL;
    }

    quark_sock_t fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == QUARK_INVALID_SOCK) {
        char msg[128];
        net_compat_strerror(msg, sizeof(msg));
        if (err) snprintf(err, errlen, "socket(): %s", msg);
        return NULL;
    }

    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons((uint16_t)port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        char msg[128];
        net_compat_strerror(msg, sizeof(msg));
        if (err) snprintf(err, errlen, "bind(:%d): %s", port, msg);
        net_compat_close(fd);
        return NULL;
    }
    if (listen(fd, 8) != 0) {
        char msg[128];
        net_compat_strerror(msg, sizeof(msg));
        if (err) snprintf(err, errlen, "listen(): %s", msg);
        net_compat_close(fd);
        return NULL;
    }

    tcp_listener_t *l = calloc(1, sizeof(*l));
    l->fd = fd;
    return l;
}

void tcp_listener_close(tcp_listener_t *l)
{
    if (!l) return;

    shutdown(l->fd, QUARK_SHUT_RDWR);
    net_compat_close(l->fd);
    free(l);
}

tcp_client_t *tcp_listener_accept(tcp_listener_t *l)
{
    struct sockaddr_in peer;
    socklen_t peer_len = sizeof(peer);
    quark_sock_t fd = accept(l->fd, (struct sockaddr *)&peer, &peer_len);
    if (fd == QUARK_INVALID_SOCK) return NULL;

    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));

    tcp_client_t *c = calloc(1, sizeof(*c));
    c->fd = fd;
    if (!inet_ntop(AF_INET, &peer.sin_addr, c->remote_addr, sizeof(c->remote_addr)))
        snprintf(c->remote_addr, sizeof(c->remote_addr), "unknown");
    return c;
}

void tcp_client_close(tcp_client_t *c)
{
    if (!c) return;
    net_compat_close(c->fd);
    free(c);
}

const char *tcp_client_remote_addr(tcp_client_t *c) { return c->remote_addr; }

static int tcp_read(void *ctx, void *buf, int len)
{
    tcp_client_t *c = ctx;
    int received = 0;
    unsigned char *p = buf;
    while (received < len) {
        int r = recv(c->fd, (char *)(p + received), len - received, 0);
        if (r <= 0) return -1;
        received += r;
    }
    return 0;
}

static int tcp_write(void *ctx, const void *buf, int len)
{
    tcp_client_t *c = ctx;
    int sent = 0;
    const unsigned char *p = buf;
    while (sent < len) {
        int w = send(c->fd, (const char *)(p + sent), len - sent, 0);
        if (w <= 0) return -1;
        sent += w;
    }
    return 0;
}

void tcp_client_get_transport(tcp_client_t *c, quark_transport_t *t)
{
    t->ctx = c;
    t->read = tcp_read;
    t->write = tcp_write;
}
