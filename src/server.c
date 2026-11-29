#include "server.h"
#include "cf.h"
#include "cmdblock.h"
#include "tcp_transport.h"
#include "usb_transport.h"
#include "compat_win.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_TRACKED SERVER_MAX_CONNECTIONS

typedef struct {
    bool  in_use;
    char  kind[8];
    char  label[SERVER_MAX_CONN_LABEL];
    char  console_id[64];
    char  usb_device_id[USB_DEVICE_ID_LEN];
} tracked_conn_t;

static settings_t     *s_settings = NULL;
static pthread_mutex_t s_settings_lock = PTHREAD_MUTEX_INITIALIZER;

static pthread_mutex_t s_conn_lock = PTHREAD_MUTEX_INITIALIZER;
static tracked_conn_t  s_conns[MAX_TRACKED];

static server_log_cb   s_log_cb = NULL;

static pthread_t     s_usb_thread;
static bool           s_usb_thread_running = false;
static volatile bool  s_stop = false;

static pthread_t       s_tcp_thread;
static bool             s_tcp_thread_running = false;
static pthread_mutex_t  s_tcp_lock = PTHREAD_MUTEX_INITIALIZER;
static tcp_listener_t  *s_tcp_listener = NULL;

static void logline(const char *fmt, ...)
{
    if (!s_log_cb) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    s_log_cb(buf);
}

void server_set_log_cb(server_log_cb cb) { s_log_cb = cb; }

void server_lock_settings(void)   { pthread_mutex_lock(&s_settings_lock); }
void server_unlock_settings(void) { pthread_mutex_unlock(&s_settings_lock); }

static int sp_count(void *ctx)
{
    (void)ctx;
    pthread_mutex_lock(&s_settings_lock);
    int n = s_settings->num_paths;
    pthread_mutex_unlock(&s_settings_lock);
    return n;
}

static bool sp_get(void *ctx, int idx, char *name, size_t name_sz, char *path, size_t path_sz)
{
    (void)ctx;
    pthread_mutex_lock(&s_settings_lock);
    bool ok = idx >= 0 && idx < s_settings->num_paths;
    if (ok) {
        snprintf(name, name_sz, "%s", s_settings->paths[idx].name);
        snprintf(path, path_sz, "%s", s_settings->paths[idx].path);
    }
    pthread_mutex_unlock(&s_settings_lock);
    return ok;
}

static int conn_add(const char *kind, const char *label)
{
    pthread_mutex_lock(&s_conn_lock);
    int slot = -1;
    for (int i = 0; i < MAX_TRACKED; i++) {
        if (!s_conns[i].in_use) { slot = i; break; }
    }
    if (slot >= 0) {
        memset(&s_conns[slot], 0, sizeof(s_conns[slot]));
        s_conns[slot].in_use = true;
        snprintf(s_conns[slot].kind, sizeof(s_conns[slot].kind), "%s", kind);
        snprintf(s_conns[slot].label, sizeof(s_conns[slot].label), "%s", label);
    }
    pthread_mutex_unlock(&s_conn_lock);
    return slot;
}

static void conn_set_usb_id(int slot, const char *device_id)
{
    if (slot < 0) return;
    pthread_mutex_lock(&s_conn_lock);
    snprintf(s_conns[slot].usb_device_id, sizeof(s_conns[slot].usb_device_id), "%s", device_id);
    pthread_mutex_unlock(&s_conn_lock);
}

static void conn_update_console_id(int slot, const char *cid)
{
    if (slot < 0 || !cid[0]) return;
    pthread_mutex_lock(&s_conn_lock);
    if (s_conns[slot].in_use)
        snprintf(s_conns[slot].console_id, sizeof(s_conns[slot].console_id), "%s", cid);
    pthread_mutex_unlock(&s_conn_lock);
}

static void conn_remove(int slot)
{
    if (slot < 0) return;
    pthread_mutex_lock(&s_conn_lock);
    s_conns[slot].in_use = false;
    pthread_mutex_unlock(&s_conn_lock);
}

int server_get_connections(server_connection_t out[], int max_out)
{
    pthread_mutex_lock(&s_conn_lock);
    int n = 0;
    for (int i = 0; i < MAX_TRACKED && n < max_out; i++) {
        if (!s_conns[i].in_use) continue;
        snprintf(out[n].kind, sizeof(out[n].kind), "%s", s_conns[i].kind);
        snprintf(out[n].label, sizeof(out[n].label), "%s", s_conns[i].label);
        snprintf(out[n].console_id, sizeof(out[n].console_id), "%s", s_conns[i].console_id);
        n++;
    }
    pthread_mutex_unlock(&s_conn_lock);
    return n;
}

static void run_session(quark_transport_t *t, int conn_slot)
{
    cf_session_t sess;
    cf_session_init(&sess);

    for (;;) {
        cmdblock_t block;
        cmdblock_init(&block, t);
        if (!block.valid) break;

        int32_t cmd_id = cmdblock_validate(&block);
        cf_dispatch(cmd_id, &block, &sess);

        if (sess.console_id[0]) conn_update_console_id(conn_slot, sess.console_id);
    }

    cf_session_dispose(&sess);
}

typedef struct { usb_device_t *dev; int conn_slot; } usb_thread_arg_t;

static void *usb_conn_thread(void *arg_)
{
    usb_thread_arg_t *arg = arg_;
    quark_transport_t t;
    usb_device_get_transport(arg->dev, &t);

    run_session(&t, arg->conn_slot);

    logline("[USB] disconnected: %s", s_conns[arg->conn_slot].label);
    usb_device_close(arg->dev);
    conn_remove(arg->conn_slot);
    free(arg);
    return NULL;
}

static void usb_log_relay(const char *line) { logline("%s", line); }

static void *usb_scan_thread(void *arg_)
{
    (void)arg_;
    usb_transport_set_log_cb(usb_log_relay);

    while (!s_stop) {
        char known[MAX_TRACKED][USB_DEVICE_ID_LEN];
        int known_n = 0;
        pthread_mutex_lock(&s_conn_lock);
        for (int i = 0; i < MAX_TRACKED; i++) {
            if (s_conns[i].in_use && strcmp(s_conns[i].kind, "USB") == 0)
                snprintf(known[known_n++], USB_DEVICE_ID_LEN, "%s", s_conns[i].usb_device_id);
        }
        pthread_mutex_unlock(&s_conn_lock);

        usb_device_t *devs[8];
        usb_device_info_t infos[8];
        int n = usb_open_all_new(known, known_n, devs, infos, 8);

        for (int i = 0; i < n; i++) {
            char label[SERVER_MAX_CONN_LABEL];
            if (infos[i].version[0])
                snprintf(label, sizeof(label), "%s v%s%s", infos[i].app_name,
                         infos[i].version, infos[i].is_dev_build ? " (dev)" : "");
            else
                snprintf(label, sizeof(label), "%s", infos[i].app_name);

            int slot = conn_add("USB", label);
            conn_set_usb_id(slot, infos[i].device_id);
            logline("[USB] connected: %s (%s)", label, infos[i].device_id);

            usb_thread_arg_t *ta = malloc(sizeof(*ta));
            ta->dev = devs[i];
            ta->conn_slot = slot;
            pthread_t th;
            pthread_create(&th, NULL, usb_conn_thread, ta);
            pthread_detach(th);
        }

        usleep((known_n > 0 ? 3000 : 1500) * 1000);
    }
    return NULL;
}

typedef struct { tcp_client_t *client; int conn_slot; } tcp_thread_arg_t;

static void *tcp_conn_thread(void *arg_)
{
    tcp_thread_arg_t *arg = arg_;
    quark_transport_t t;
    tcp_client_get_transport(arg->client, &t);

    run_session(&t, arg->conn_slot);

    logline("[TCP] disconnected: %s", s_conns[arg->conn_slot].label);
    tcp_client_close(arg->client);
    conn_remove(arg->conn_slot);
    free(arg);
    return NULL;
}

static void *tcp_accept_thread(void *arg_)
{
    (void)arg_;
    for (;;) {
        pthread_mutex_lock(&s_tcp_lock);
        tcp_listener_t *l = s_tcp_listener;
        pthread_mutex_unlock(&s_tcp_lock);
        if (!l) break;

        tcp_client_t *c = tcp_listener_accept(l);
        if (!c) break;

        const char *addr = tcp_client_remote_addr(c);
        int slot = conn_add("NET", addr);
        logline("[TCP] connected from %s", addr);

        tcp_thread_arg_t *ta = malloc(sizeof(*ta));
        ta->client = c;
        ta->conn_slot = slot;
        pthread_t th;
        pthread_create(&th, NULL, tcp_conn_thread, ta);
        pthread_detach(th);
    }
    return NULL;
}

void server_apply_tcp_settings(void)
{
    pthread_mutex_lock(&s_tcp_lock);
    tcp_listener_t *old = s_tcp_listener;
    s_tcp_listener = NULL;
    pthread_mutex_unlock(&s_tcp_lock);
    if (old) tcp_listener_close(old);

    if (s_tcp_thread_running) {
        pthread_join(s_tcp_thread, NULL);
        s_tcp_thread_running = false;
    }

    pthread_mutex_lock(&s_settings_lock);
    bool enabled = s_settings->tcp_enabled;
    int  port    = s_settings->tcp_port;
    pthread_mutex_unlock(&s_settings_lock);

    if (!enabled) return;

    char err[160];
    tcp_listener_t *l = tcp_listener_open(port, err, sizeof(err));
    if (!l) {
        logline("[TCP] failed to listen on port %d: %s", port, err);
        return;
    }
    pthread_mutex_lock(&s_tcp_lock);
    s_tcp_listener = l;
    pthread_mutex_unlock(&s_tcp_lock);
    logline("[TCP] listening on port %d", port);

    pthread_create(&s_tcp_thread, NULL, tcp_accept_thread, NULL);
    s_tcp_thread_running = true;
}

void server_start(settings_t *settings)
{
    s_settings = settings;
    s_stop = false;
    memset(s_conns, 0, sizeof(s_conns));

    cf_special_paths_t sp = { sp_count, sp_get, NULL };
    cf_set_special_paths(&sp);

    pthread_create(&s_usb_thread, NULL, usb_scan_thread, NULL);
    s_usb_thread_running = true;

    server_apply_tcp_settings();
}

void server_stop(void)
{
    s_stop = true;

    pthread_mutex_lock(&s_tcp_lock);
    tcp_listener_t *l = s_tcp_listener;
    s_tcp_listener = NULL;
    pthread_mutex_unlock(&s_tcp_lock);
    if (l) tcp_listener_close(l);

    if (s_usb_thread_running) { pthread_join(s_usb_thread, NULL); s_usb_thread_running = false; }
    if (s_tcp_thread_running) { pthread_join(s_tcp_thread, NULL); s_tcp_thread_running = false; }

}
