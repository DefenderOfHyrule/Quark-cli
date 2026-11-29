#ifndef QUARK_TRANSPORT_H
#define QUARK_TRANSPORT_H

typedef struct quark_transport {
    void *ctx;

    int (*read)(void *ctx, void *buf, int len);

    int (*write)(void *ctx, const void *buf, int len);
} quark_transport_t;

#endif
