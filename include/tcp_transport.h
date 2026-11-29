#ifndef TCP_TRANSPORT_H
#define TCP_TRANSPORT_H

#include <stddef.h>

#include "transport.h"

#define TCP_QUARK_DEFAULT_PORT 2313

typedef struct tcp_listener tcp_listener_t;
typedef struct tcp_client   tcp_client_t;

tcp_listener_t *tcp_listener_open(int port, char *err, size_t errlen);

void tcp_listener_close(tcp_listener_t *l);

tcp_client_t *tcp_listener_accept(tcp_listener_t *l);

void tcp_client_close(tcp_client_t *c);
void tcp_client_get_transport(tcp_client_t *c, quark_transport_t *t);
const char *tcp_client_remote_addr(tcp_client_t *c);

#endif
