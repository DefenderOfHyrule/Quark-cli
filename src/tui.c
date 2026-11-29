#include "tui.h"

#include "autostart.h"
#include "perms_install.h"
#include "server.h"
#include "settings.h"
#include "version.h"
#include "term_io.h"

#include <ctype.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#define MIN_WIDTH  92
#define MIN_HEIGHT 30
#define MAX_WIDTH  120
#define MAX_HEIGHT 44

static int TUI_WIDTH  = MIN_WIDTH;
static int TUI_HEIGHT = MIN_HEIGHT;

#define MAX_LOG_LINES 200
#define LOG_LINE_LEN  180
#define PATH_BUF_LEN  1024
#define NAME_BUF_LEN  128

typedef enum {
    MODE_MAIN,
    MODE_PROMPT_PATH,
    MODE_PROMPT_NAME,
    MODE_SETTINGS,
    MODE_PROMPT_PORT,
    MODE_PERMS_PASSWORD,
    MODE_ABOUT,
} ui_mode_t;

#define ESC "\x1b"
#define CLEAR_SCREEN() fputs(ESC "[2J", stdout)
#define SETCOLOR(fg)   printf(ESC "[%dm", (fg))
#define RESETCOLOR()   fputs(ESC "[0m", stdout)
#define BOLD_ON()      fputs(ESC "[1m", stdout)
#define BOLD_OFF()     fputs(ESC "[22m", stdout)
#define HIDE_CURSOR()  fputs(ESC "[?25l", stdout)
#define SHOW_CURSOR()  fputs(ESC "[?25h", stdout)
#define ALT_ON()       fputs(ESC "[?1049h", stdout)
#define ALT_OFF()      fputs(ESC "[?1049l", stdout)

#define FG_GREEN    32
#define FG_YELLOW   33
#define FG_BLUE     34
#define FG_CYAN     36
#define FG_WHITE    37
#define FG_BR_BLACK 90
#define FG_BR_GREEN 92

static int g_xoff = 0, g_yoff = 0;
static void MOVETO(int x, int y) { printf(ESC "[%d;%dH", y + g_yoff, x + g_xoff); }

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static settings_t g_settings;
static ui_mode_t  g_mode = MODE_MAIN;

static char g_log[MAX_LOG_LINES][LOG_LINE_LEN];
static int  g_log_count = 0;
static bool g_need_redraw = true;

static int g_path_sel = 0;
static int g_settings_sel = 0;

static char g_prompt_buf[PATH_BUF_LEN] = { 0 };
static int  g_prompt_len = 0;
static char g_prompt_label[80] = { 0 };
static char g_pending_path[PATH_BUF_LEN] = { 0 };
static bool g_prompt_mask = false;

static char g_perms_script_path[512] = { 0 };
static int  g_perms_attempts = 0;

static bool           g_should_quit = false;
static volatile sig_atomic_t g_resize_pending = 0;
static bool           g_too_small = false;

static void log_append(const char *line)
{
    pthread_mutex_lock(&g_lock);
    if (g_log_count < MAX_LOG_LINES) {
        snprintf(g_log[g_log_count++], LOG_LINE_LEN, "%s", line);
    } else {
        memmove(g_log[0], g_log[1], (size_t)(MAX_LOG_LINES - 1) * LOG_LINE_LEN);
        snprintf(g_log[MAX_LOG_LINES - 1], LOG_LINE_LEN, "%s", line);
    }
    g_need_redraw = true;
    pthread_mutex_unlock(&g_lock);
}

static void tui_log_cb(const char *line) { log_append(line); }

static void restore_terminal(void)
{
    term_io_restore();
    ALT_OFF();
    SHOW_CURSOR();
    RESETCOLOR();
    fflush(stdout);
}

#ifndef _WIN32
static void sig_fatal(int s) { (void)s; restore_terminal(); _exit(1); }
static void sig_winch(int s) { (void)s; g_resize_pending = 1; }
#endif

static int setup_terminal(void)
{
    if (!term_io_setup()) return -1;
    ALT_ON(); HIDE_CURSOR(); fflush(stdout);
#ifndef _WIN32
    signal(SIGINT, sig_fatal);
    signal(SIGTERM, sig_fatal);
    signal(SIGWINCH, sig_winch);
#endif
    return 0;
}

static void recompute_layout(void)
{
    int cols, rows;
    term_io_get_size(&cols, &rows);
    if (cols < MIN_WIDTH || rows < MIN_HEIGHT) { g_too_small = true; return; }
    g_too_small = false;
    TUI_WIDTH  = cols > MAX_WIDTH  ? MAX_WIDTH  : cols;
    TUI_HEIGHT = rows > MAX_HEIGHT ? MAX_HEIGHT : rows;
    g_xoff = (cols - TUI_WIDTH) / 2;
    g_yoff = (rows - TUI_HEIGHT) / 2;
    if (g_xoff < 0) g_xoff = 0;
    if (g_yoff < 0) g_yoff = 0;
}

static void puts_at(int x, int y, const char *s) { MOVETO(x, y); fputs(s, stdout); }

static void pads(int x, int y, const char *s, int w)
{
    MOVETO(x, y);
    int n = (int)strlen(s);
    if (n > w) n = w;
    fwrite(s, 1, (size_t)n, stdout);
    for (int i = n; i < w; i++) fputc(' ', stdout);
}

static void hline(int y, int x1, int x2)
{
    MOVETO(x1, y);
    for (int x = x1; x <= x2; x++) fputs("\u2500", stdout);
}

static void draw_box(int x1, int y1, int x2, int y2, const char *title)
{
    MOVETO(x1, y1); fputs("\u256d", stdout);
    for (int x = x1 + 1; x < x2; x++) fputs("\u2500", stdout);
    fputs("\u256e", stdout);
    for (int y = y1 + 1; y < y2; y++) { MOVETO(x1, y); fputs("\u2502", stdout); MOVETO(x2, y); fputs("\u2502", stdout); }
    MOVETO(x1, y2); fputs("\u2570", stdout);
    for (int x = x1 + 1; x < x2; x++) fputs("\u2500", stdout);
    fputs("\u256f", stdout);
    if (title && title[0]) {
        BOLD_ON();
        puts_at(x1 + 2, y1, " ");
        printf(" %s ", title);
        BOLD_OFF();
    }
}

static void build_pill(char *buf, size_t bufsz)
{
    server_connection_t conns[SERVER_MAX_CONNECTIONS];
    int n = server_get_connections(conns, SERVER_MAX_CONNECTIONS);
    if (n == 0) { snprintf(buf, bufsz, "Listening for a connection..."); return; }

    int usb = 0, net = 0;
    char first_usb[100] = { 0 }, first_net[100] = { 0 };
    for (int i = 0; i < n; i++) {
        const char *tag = conns[i].console_id[0] ? conns[i].console_id : conns[i].label;
        if (strcmp(conns[i].kind, "USB") == 0) {
            usb++;
            if (!first_usb[0]) snprintf(first_usb, sizeof(first_usb), "%s", tag);
        } else {
            net++;
            if (!first_net[0]) snprintf(first_net, sizeof(first_net), "%s", tag);
        }
    }

    char usb_part[128] = { 0 }, net_part[128] = { 0 };
    if (usb == 1)      snprintf(usb_part, sizeof(usb_part), "USB: %s", first_usb);
    else if (usb > 1)  snprintf(usb_part, sizeof(usb_part), "USB (%d)", usb);
    if (net == 1)      snprintf(net_part, sizeof(net_part), "Network: %s", first_net);
    else if (net > 1)  snprintf(net_part, sizeof(net_part), "Network (%d)", net);

    if (usb_part[0] && net_part[0]) snprintf(buf, bufsz, "%s   %s", usb_part, net_part);
    else if (usb_part[0])           snprintf(buf, bufsz, "%s", usb_part);
    else                             snprintf(buf, bufsz, "%s", net_part);
}

static void draw_main(void)
{
    CLEAR_SCREEN();

    BOLD_ON(); SETCOLOR(FG_BR_GREEN);
    puts_at(2, 1, "Quark-cli"); RESETCOLOR();
#if defined(__linux__)
    printf(" v%s (Linux)", QUARK_CLI_VER_STR);
#elif defined(__APPLE__)
    printf(" v%s (macOS)", QUARK_CLI_VER_STR);
#elif defined(__FreeBSD__)
    printf(" v%s (FreeBSD)", QUARK_CLI_VER_STR);
#elif defined(__NetBSD__)
    printf(" v%s (NetBSD)", QUARK_CLI_VER_STR);
#elif defined(__OpenBSD__)
    printf(" v%s (OpenBSD)", QUARK_CLI_VER_STR);
#elif defined(_WIN32)
    printf(" v%s (Windows)", QUARK_CLI_VER_STR);
#else
    printf(" v%s", QUARK_CLI_VER_STR);
#endif
    BOLD_OFF();

    char pill[256];
    build_pill(pill, sizeof(pill));
    SETCOLOR(FG_CYAN);
    puts_at(TUI_WIDTH - (int)strlen(pill) - 2, 1, pill);
    RESETCOLOR();

    hline(2, 1, TUI_WIDTH);

    int paths_y1 = 3, paths_y2 = 14;
    draw_box(1, paths_y1, TUI_WIDTH, paths_y2, "Content Paths (what Leaflet browses on this PC)");
    if (g_settings.num_paths == 0) {
        SETCOLOR(FG_BR_BLACK);
        puts_at(4, paths_y1 + 2, "(none yet, press A to add a folder)");
        RESETCOLOR();
    } else {
        int max_rows = paths_y2 - paths_y1 - 1;
        for (int i = 0; i < g_settings.num_paths && i < max_rows; i++) {
            bool sel = (i == g_path_sel);
            char row[TUI_WIDTH];
            snprintf(row, sizeof(row), "%-20s %s", g_settings.paths[i].name, g_settings.paths[i].path);
            if (sel) { SETCOLOR(FG_BR_GREEN); puts_at(3, paths_y1 + 1 + i, ">"); }
            pads(5, paths_y1 + 1 + i, row, TUI_WIDTH - 7);
            if (sel) RESETCOLOR();
        }
    }

    int log_y1 = paths_y2 + 1, log_y2 = TUI_HEIGHT - 3;
    draw_box(1, log_y1, TUI_WIDTH, log_y2, "Log");
    pthread_mutex_lock(&g_lock);
    int max_log_rows = log_y2 - log_y1 - 1;
    int start = g_log_count > max_log_rows ? g_log_count - max_log_rows : 0;
    for (int i = 0; i < max_log_rows; i++) {
        int idx = start + i;
        pads(3, log_y1 + 1 + i, idx < g_log_count ? g_log[idx] : "", TUI_WIDTH - 4);
    }
    pthread_mutex_unlock(&g_lock);

    hline(TUI_HEIGHT - 2, 1, TUI_WIDTH);
    SETCOLOR(FG_BR_BLACK);
    const char *perms_hint = (!perms_running_as_root() && !perms_is_installed()) ? "  [X] install device access" : "";
    MOVETO(2, TUI_HEIGHT - 1);
    printf("[A]dd path  [D]elete  [Up/Down] select  [S]ettings%s  [L]og clear  [?]about  [Q]uit",
           perms_hint);
    RESETCOLOR();
    fflush(stdout);
}

#define SETTINGS_ROW_COUNT 4

static void draw_settings(void)
{
    CLEAR_SCREEN();
    draw_box(1, 1, TUI_WIDTH, TUI_HEIGHT - 1, "Settings");

    char rows[SETTINGS_ROW_COUNT][160];
    snprintf(rows[0], sizeof(rows[0]), "Network (TCP) hosting:  %s", g_settings.tcp_enabled ? "ON" : "OFF");
    snprintf(rows[1], sizeof(rows[1]), "TCP port:               %d", g_settings.tcp_port);
    snprintf(rows[2], sizeof(rows[2]), "Launch on boot:         %s",
             autostart_is_enabled() ? "ON" : "OFF");
    if (perms_mechanism() == PERMS_MECHANISM_NONE) {
        snprintf(rows[3], sizeof(rows[3]), "Device access: not needed on this platform");
    } else if (perms_running_as_root()) {
        snprintf(rows[3], sizeof(rows[3]), "Device access (%s): not needed, running as root",
                 perms_mechanism_name());
    } else {
        snprintf(rows[3], sizeof(rows[3]), "Device access (%s): %s %s", perms_mechanism_name(),
                 perms_is_installed() ? "installed" : "NOT installed",
                 perms_is_installed() ? "" : "[Enter to install]");
    }

    for (int i = 0; i < SETTINGS_ROW_COUNT; i++) {
        bool sel = (i == g_settings_sel);
        if (sel) { SETCOLOR(FG_BR_GREEN); puts_at(3, 3 + i * 2, ">"); }
        pads(5, 3 + i * 2, rows[i], TUI_WIDTH - 7);
        if (sel) RESETCOLOR();
    }

    SETCOLOR(FG_BR_BLACK);
    puts_at(3, TUI_HEIGHT - 3,
        "[Up/Down] select  [Enter/Space] toggle or edit  [Esc/S] back");
    RESETCOLOR();
    fflush(stdout);
}

static void draw_about(void)
{
    CLEAR_SCREEN();
    draw_box(1, 1, TUI_WIDTH, TUI_HEIGHT - 1, "About");
    int y = 3;
    char line[160];
    snprintf(line, sizeof(line), "%s v%s", QUARK_CLI_NAME, QUARK_CLI_VER_STR); puts_at(3, y++, line);
    y++;
    puts_at(3, y++, "Terminal USB/network host for Leaflet (and Goldleaf) on");
    puts_at(3, y++, "Linux, macOS, FreeBSD, NetBSD, OpenBSD and Windows.");
    y++;
    puts_at(3, y++, "A from-scratch C99 reimplementation of Quark.NET's protocol.");
    puts_at(3, y++, "It allows you to access your computer's filesystem in Leaflet over USB");
    puts_at(3, y++, "or your local network, so Leaflet can browse folders on your PC and transfer files.");
    y++;
    puts_at(3, y++, "Based on:");
    puts_at(3, y++, "  Quark.NET (desktop) by DefenderOfHyrule");
    puts_at(3, y++, "  OmniRCM-cli by DefenderOfHyrule (project structure & build system)");
    puts_at(3, y++, "  the original Java-based Quark by XorTroll, and Goldleaf's USB protocol");
    y++;
    snprintf(line, sizeof(line), "Device access mechanism on this build: %s", perms_mechanism_name());
    puts_at(3, y++, line);

    SETCOLOR(FG_BR_BLACK);
    puts_at(3, TUI_HEIGHT - 3, "[Esc/? ] back");
    RESETCOLOR();
    fflush(stdout);
}

static void start_prompt(ui_mode_t mode, const char *label, const char *prefill)
{
    g_mode = mode;
    g_prompt_mask = false;
    snprintf(g_prompt_label, sizeof(g_prompt_label), "%s", label);
    snprintf(g_prompt_buf, sizeof(g_prompt_buf), "%s", prefill ? prefill : "");
    g_prompt_len = (int)strlen(g_prompt_buf);
}

static void draw_prompt_overlay(void)
{
    int w = TUI_WIDTH - 10, x1 = 5, y1 = TUI_HEIGHT / 2 - 2, y2 = y1 + 3;
    draw_box(x1, y1, x1 + w, y2, NULL);
    pads(x1 + 2, y1 + 1, g_prompt_label, w - 3);
    char line[PATH_BUF_LEN + 2];
    if (g_prompt_mask) {
        int shown = g_prompt_len;
        if (shown > (int)sizeof(line) - 4) shown = (int)sizeof(line) - 4;
        line[0] = '>'; line[1] = ' ';
        for (int i = 0; i < shown; i++) line[2 + i] = '*';
        line[2 + shown] = '\0';
    } else {
        snprintf(line, sizeof(line), "> %s", g_prompt_buf);
    }
    SETCOLOR(FG_YELLOW);
    pads(x1 + 2, y1 + 2, line, w - 3);
    RESETCOLOR();
    fflush(stdout);
}

static int read_key_timeout(int timeout_ms)
{
    if (!term_io_key_ready(timeout_ms)) return -1;

    int c = term_io_read_byte();
    if (c < 0) return -1;
    if (c == 0x1b) {
        if (term_io_key_ready(40)) {
            int c2 = term_io_read_byte();
            if (c2 == '[') {
                if (term_io_key_ready(40)) {
                    int c3 = term_io_read_byte();
                    switch (c3) {
                        case 'A': return 0x100;
                        case 'B': return 0x101;
                    }
                }
            }
            return -1;
        }
        return 0x1b;
    }
    return c;
}

static void default_name_from_path(const char *path, char *out, size_t outsz)
{
    char tmp[PATH_BUF_LEN];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    while (len > 0 && tmp[len - 1] == '/') tmp[--len] = '\0';
    const char *slash = strrchr(tmp, '/');
    const char *name = slash ? slash + 1 : tmp;
    snprintf(out, outsz, "%s", name[0] ? name : "path");
}

typedef struct { char password[256]; } perms_thread_arg_t;

static void *perms_install_thread(void *arg_)
{
    perms_thread_arg_t *a = arg_;
    int rc = perms_run_elevated_script(g_perms_script_path, a->password);
    memset(a->password, 0, sizeof(a->password));
    free(a);

    if (rc == PERMS_ELEVATE_SUCCESS) {
        g_perms_attempts = 0;
        if (perms_mechanism() == PERMS_MECHANISM_WDI) {
            log_append("Driver installed. Unplug and replug your Switch (running Leaflet).");
        } else {
            log_append("Rule installed. Unplug and replug your Switch (running Leaflet).");
            log_append("You may also need to log out and back in for the new group to apply.");
        }
    } else if (rc == PERMS_ELEVATE_BAD_USER) {
        g_perms_attempts = 0;
        log_append("Could not tell which user to grant access to.");
        log_append("Run this via sudo, or via plain su (not su -), from your normal account.");
    } else if (rc == PERMS_ELEVATE_NO_SUDO) {
        g_perms_attempts = 0;
        char hint[400];
        perms_manual_run_hint(g_perms_script_path, hint, sizeof(hint));
        log_append("sudo was not found on this system.");
        char msg[460];
        snprintf(msg, sizeof(msg), "Run manually as root: %s (plain su, not su -)", hint);
        log_append(msg);
    } else {
        g_perms_attempts++;
        if (g_perms_attempts < 3) {
            char msg[96];
            snprintf(msg, sizeof(msg), "sudo rejected (attempt %d/3). Press X to retry.", g_perms_attempts);
            log_append(msg);
        } else {
            g_perms_attempts = 0;
            log_append("sudo failed 3 times. Check that your user is in sudoers.");
            char msg[460];
            snprintf(msg, sizeof(msg), "Or run manually: sudo sh '%s'", g_perms_script_path);
            log_append(msg);
        }
    }
    return NULL;
}

static void start_perms_install(const char *password)
{
    perms_thread_arg_t *a = calloc(1, sizeof(*a));
    if (!a) return;
    snprintf(a->password, sizeof(a->password), "%s", password);
    pthread_t th;
    pthread_create(&th, NULL, perms_install_thread, a);
    pthread_detach(th);
}

static void handle_key_main(int k)
{
    switch (k) {
        case 'q': case 'Q': g_should_quit = true; break;
        case 0x100: if (g_path_sel > 0) g_path_sel--; break;
        case 0x101: if (g_path_sel < g_settings.num_paths - 1) g_path_sel++; break;
        case 'a': case 'A':
            start_prompt(MODE_PROMPT_PATH, "Folder path (absolute, e.g. /home/you/switch):", "");
            break;
        case 'd': case 'D':
            if (g_settings.num_paths > 0) {
                server_lock_settings();
                settings_remove_path(&g_settings, g_path_sel);
                server_unlock_settings();
                settings_save(&g_settings);
                if (g_path_sel >= g_settings.num_paths) g_path_sel = g_settings.num_paths - 1;
                if (g_path_sel < 0) g_path_sel = 0;
                log_append("Removed content path.");
            }
            break;
        case 's': case 'S': g_mode = MODE_SETTINGS; g_settings_sel = 0; break;
        case '?': g_mode = MODE_ABOUT; break;
        case 'l': case 'L':
            pthread_mutex_lock(&g_lock);
            g_log_count = 0;
            pthread_mutex_unlock(&g_lock);
            break;
        case 'x': case 'X':
            if (!perms_is_installed() && perms_mechanism() != PERMS_MECHANISM_NONE) {
                char err[160];
                const char *path = perms_write_install_script(err, sizeof(err));
                if (!path) {
                    log_append(err);
                    break;
                }
                snprintf(g_perms_script_path, sizeof(g_perms_script_path), "%s", path);
                if (perms_running_as_root() || !perms_supports_piped_elevation()) {
                    log_append("Installing...");
                    start_perms_install("");
                } else {
                    const char *label = perms_sudo_available()
                        ? "Sudo password to install the device access rule:"
                        : "Root password (via su) to install the device access rule:";
                    start_prompt(MODE_PERMS_PASSWORD, label, "");
                    g_prompt_mask = true;
                }
            }
            break;
        default: break;
    }
}

static void handle_key_settings(int k)
{
    switch (k) {
        case 0x1b: case 's': case 'S': g_mode = MODE_MAIN; break;
        case 0x100: if (g_settings_sel > 0) g_settings_sel--; break;
        case 0x101: if (g_settings_sel < SETTINGS_ROW_COUNT - 1) g_settings_sel++; break;
        case '\r': case '\n': case ' ':
            if (g_settings_sel == 0) {
                server_lock_settings();
                g_settings.tcp_enabled = !g_settings.tcp_enabled;
                server_unlock_settings();
                settings_save(&g_settings);
                server_apply_tcp_settings();
                log_append(g_settings.tcp_enabled ? "TCP hosting enabled." : "TCP hosting disabled.");
            } else if (g_settings_sel == 1) {
                char buf[16];
                snprintf(buf, sizeof(buf), "%d", g_settings.tcp_port);
                start_prompt(MODE_PROMPT_PORT, "TCP port (1-65535):", buf);
            } else if (g_settings_sel == 2) {
                bool enable = !autostart_is_enabled();
                char err[200];
                if (autostart_set(enable, err, sizeof(err))) {
                    g_settings.launch_on_boot = enable;
                    settings_save(&g_settings);
                    log_append(enable ? "Launch on boot enabled." : "Launch on boot disabled.");
                } else {
                    log_append(err);
                }
            } else if (g_settings_sel == 3 && !perms_running_as_root() && !perms_is_installed()) {
                handle_key_main('x');
            }
            break;
        default: break;
    }
}

static void handle_key_prompt(int k)
{
    if (k == 0x1b) {
        if (g_mode == MODE_PERMS_PASSWORD) memset(g_prompt_buf, 0, sizeof(g_prompt_buf));
        g_prompt_mask = false;
        g_mode = MODE_MAIN;
        return;
    }
    if (k == 0x7f || k == 0x08) {
        if (g_prompt_len > 0) g_prompt_buf[--g_prompt_len] = '\0';
        return;
    }
    if (k == '\r' || k == '\n') {
        if (g_mode == MODE_PROMPT_PATH) {
            if (g_prompt_buf[0]) {
                snprintf(g_pending_path, sizeof(g_pending_path), "%s", g_prompt_buf);
                char def_name[NAME_BUF_LEN];
                default_name_from_path(g_pending_path, def_name, sizeof(def_name));
                start_prompt(MODE_PROMPT_NAME, "Name for this content path:", def_name);
            } else {
                g_mode = MODE_MAIN;
            }
        } else if (g_mode == MODE_PROMPT_NAME) {
            server_lock_settings();
            bool ok = settings_add_path(&g_settings, g_prompt_buf[0] ? g_prompt_buf : "path", g_pending_path);
            server_unlock_settings();
            if (ok) {
                settings_save(&g_settings);
                char msg[300];
                snprintf(msg, sizeof(msg), "Added content path \"%s\" -> %s", g_prompt_buf, g_pending_path);
                log_append(msg);
            } else {
                log_append("Could not add content path (list full).");
            }
            g_mode = MODE_MAIN;
        } else if (g_mode == MODE_PROMPT_PORT) {
            int port = atoi(g_prompt_buf);
            if (port > 0 && port < 65536) {
                server_lock_settings();
                g_settings.tcp_port = port;
                server_unlock_settings();
                settings_save(&g_settings);
                server_apply_tcp_settings();
                char msg[64];
                snprintf(msg, sizeof(msg), "TCP port set to %d.", port);
                log_append(msg);
            } else {
                log_append("Invalid port, left unchanged.");
            }
            g_mode = MODE_SETTINGS;
        } else if (g_mode == MODE_PERMS_PASSWORD) {
            char pw_copy[256];
            snprintf(pw_copy, sizeof(pw_copy), "%s", g_prompt_buf);
            memset(g_prompt_buf, 0, sizeof(g_prompt_buf));
            g_prompt_len = 0;
            g_prompt_mask = false;
            g_mode = MODE_MAIN;
            log_append("Installing...");
            start_perms_install(pw_copy);
            memset(pw_copy, 0, sizeof(pw_copy));
        }
        return;
    }
    if (k >= 0x20 && k < 0x7f && g_prompt_len < (int)sizeof(g_prompt_buf) - 1) {
        g_prompt_buf[g_prompt_len++] = (char)k;
        g_prompt_buf[g_prompt_len] = '\0';
    }
}

int tui_run(void)
{
    settings_load(&g_settings);

    server_set_log_cb(tui_log_cb);
    server_start(&g_settings);

    recompute_layout();
    if (g_too_small) {
        fprintf(stderr, "Terminal too small (need at least %dx%d). Try --daemon instead.\n",
                MIN_WIDTH, MIN_HEIGHT);
        server_stop();
        return 1;
    }

    if (setup_terminal() != 0) {
        fprintf(stderr, "Could not set up the terminal (not a TTY?). Try --daemon instead.\n");
        server_stop();
        return 1;
    }

    log_append("Quark-cli started. Waiting for a Switch running Leaflet...");
    if (!perms_running_as_root() && !perms_is_installed() && perms_mechanism() != PERMS_MECHANISM_NONE) {
        char msg[160];
        if (perms_mechanism() == PERMS_MECHANISM_WDI) {
            snprintf(msg, sizeof(msg), "USB driver not installed yet. Press X to set it up.");
        } else {
            snprintf(msg, sizeof(msg), "%s device-access rule not installed yet. Press X to set it up.",
                     perms_mechanism_name());
        }
        log_append(msg);
    }

    while (!g_should_quit) {
#ifdef _WIN32
        {
            int cur_cols, cur_rows;
            term_io_get_size(&cur_cols, &cur_rows);
            static int s_last_cols = -1, s_last_rows = -1;
            if (cur_cols != s_last_cols || cur_rows != s_last_rows) {
                s_last_cols = cur_cols; s_last_rows = cur_rows;
                g_resize_pending = 1;
            }
        }
#endif
        if (g_resize_pending) {
            g_resize_pending = 0;
            pthread_mutex_lock(&g_lock);
            recompute_layout();
            g_need_redraw = true;
            pthread_mutex_unlock(&g_lock);
        }

        pthread_mutex_lock(&g_lock);
        bool dirty = g_need_redraw;
        g_need_redraw = false;
        pthread_mutex_unlock(&g_lock);

        if (dirty || g_mode != MODE_MAIN) {
            if (g_too_small) {
                CLEAR_SCREEN();
                printf(ESC "[1;1HTerminal too small (need %dx%d)", MIN_WIDTH, MIN_HEIGHT);
                fflush(stdout);
            } else {
                switch (g_mode) {
                    case MODE_MAIN:     draw_main(); break;
                    case MODE_SETTINGS: draw_settings(); break;
                    case MODE_ABOUT:    draw_about(); break;
                    default:            draw_main(); draw_prompt_overlay(); break;
                }
            }
        }

        int k = read_key_timeout(300);
        if (k < 0) continue;

        switch (g_mode) {
            case MODE_MAIN:     handle_key_main(k); break;
            case MODE_SETTINGS: handle_key_settings(k); break;
            case MODE_ABOUT:    if (k == 0x1b || k == '?') g_mode = MODE_MAIN; break;
            default:             handle_key_prompt(k); break;
        }
        g_need_redraw = true;
    }

    server_stop();
    restore_terminal();
    printf("Quark-cli stopped.\n");
    return 0;
}
