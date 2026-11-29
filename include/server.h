#ifndef SERVER_H
#define SERVER_H

#include <stddef.h>

#include "settings.h"

#define SERVER_MAX_CONN_LABEL 160
#define SERVER_MAX_CONNECTIONS 32

typedef struct {
    char kind[8];
    char label[SERVER_MAX_CONN_LABEL];
    char console_id[64];
} server_connection_t;

typedef void (*server_log_cb)(const char *line);
void server_set_log_cb(server_log_cb cb);

void server_start(settings_t *settings);
void server_stop(void);

void server_apply_tcp_settings(void);

void server_lock_settings(void);
void server_unlock_settings(void);

int server_get_connections(server_connection_t out[], int max_out);

#endif
