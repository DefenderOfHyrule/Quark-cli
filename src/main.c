#include "autostart.h"
#include "perms_install.h"
#include "server.h"
#include "settings.h"
#include "tui.h"
#include "usb_transport.h"
#include "version.h"
#include "compat_win.h"

#ifdef _WIN32
#include "wdi_install.h"
#include "tray.h"
#endif

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifndef _WIN32
#include <unistd.h>
#endif

static void daemon_timestamp(char *buf, size_t bufsz)
{
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    strftime(buf, bufsz, "%H:%M:%S", &tmv);
}

static void daemon_log(const char *line)
{
    char ts[16];
    daemon_timestamp(ts, sizeof(ts));
    printf("[%s] %s\n", ts, line);
    fflush(stdout);
}

static volatile sig_atomic_t g_daemon_stop = 0;
static void daemon_signal(int sig) { (void)sig; g_daemon_stop = 1; }

#ifdef _WIN32
static settings_t g_daemon_settings;

static void tray_tui_start(void)
{
    server_stop();
}

static void tray_tui_exit(void)
{
    settings_load(&g_daemon_settings);
    server_start(&g_daemon_settings);
}

static void tray_quit(void) { g_daemon_stop = 1; }

static bool daemon_tray_start(void)
{
    tray_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.app_name     = QUARK_CLI_NAME;
    cfg.icon_rgb     = 0x6C5CE7;
    cfg.on_tui_start = tray_tui_start;
    cfg.on_tui_exit  = tray_tui_exit;
    cfg.on_quit      = tray_quit;
    if (!tray_start(&cfg)) return false;

    tray_detach_console_if_owned();
    return true;
}
#endif

static int run_daemon(void)
{
#ifdef _WIN32
    if (!tray_single_instance("Quark-cli-daemon")) {
        fprintf(stderr, "%s is already running in the background (look for its tray icon).\n",
                QUARK_CLI_NAME);
        return 0;
    }
    settings_t *settings = &g_daemon_settings;
    bool tray_on = daemon_tray_start();
#else
    settings_t settings_storage;
    settings_t *settings = &settings_storage;
#endif
    settings_load(settings);

    char ts[16];
    daemon_timestamp(ts, sizeof(ts));
    printf("[%s] %s v%s daemon starting.\n", ts, QUARK_CLI_NAME, QUARK_CLI_VER_STR);
    printf("[%s] %d content path(s) configured.\n", ts, settings->num_paths);
    if (settings->tcp_enabled)
        printf("[%s] TCP enabled on port %d.\n", ts, settings->tcp_port);
    else
        printf("[%s] TCP disabled (USB only).\n", ts);

    if (!perms_running_as_root() && !perms_is_installed()) {
        if (perms_mechanism() == PERMS_MECHANISM_WDI) {
            printf("[%s] Note: USB driver not installed yet. Sessions may fail\n", ts);
            printf("  to open until it is (run quark-cli without --daemon and press X in the TUI).\n");
        } else {
            printf("[%s] Note: %s device-access rule not installed yet. USB\n",
                   ts, perms_mechanism_name());
            printf("  sessions may fail to open unless this is run as root, or the rule is\n");
            printf("  installed (run quark-cli without --daemon and press X in the TUI).\n");
        }
    }
    fflush(stdout);

    server_set_log_cb(daemon_log);
    server_start(settings);

    signal(SIGINT,  daemon_signal);
    signal(SIGTERM, daemon_signal);

    while (!g_daemon_stop) usleep(200000);

#ifdef _WIN32

    if (tray_on) tray_stop();
#endif

    daemon_timestamp(ts, sizeof(ts));
    printf("[%s] Shutting down.\n", ts);
    fflush(stdout);
    server_stop();
    return 0;
}

static void print_usage(const char *argv0)
{
    fprintf(stderr, "usage: %s [--daemon] | [--install-perms] | [--test-usb] | [--about] | [--help]\n", argv0);
    fprintf(stderr, "  (no arguments)     launch the interactive TUI\n");
    fprintf(stderr, "  --daemon           headless USB+TCP host, no TUI (see \"Launch on boot\");\n");
    fprintf(stderr, "                     on Windows it lives in the tray and can open the TUI from there\n");
    fprintf(stderr, "  --install-perms    print/install the device-access rule or driver for\n");
    fprintf(stderr, "                     this platform, non-interactively\n");
    fprintf(stderr, "  --test-usb         check that libusb initializes and can enumerate USB\n");
    fprintf(stderr, "                     devices on this system, no Switch required\n");
    fprintf(stderr, "  --about,-v         print version and credits, then exit\n");
    fprintf(stderr, "  --help,-h          show this message\n");
}

static void print_about(void)
{
    printf("%s v%s\n", QUARK_CLI_NAME, QUARK_CLI_VER_STR);
    printf("Terminal USB/network host for Leaflet (Goldleaf-family) on Linux, macOS,\n");
    printf("FreeBSD, NetBSD, OpenBSD & Windows.\n\n");
    printf("A from-scratch C99 reimplementation of Quark.NET's protocol engine for\n");
    printf("people who want the same tool at the command line instead of a GUI\n");
    printf("toolkit, following the same split OmniRCM-cli already made from OmniRCM.\n\n");
    printf("Based on\n");
    printf("  Quark.NET (desktop) by DefenderOfHyrule\n");
    printf("  OmniRCM-cli by DefenderOfHyrule (project structure & build system)\n");
    printf("  the original Java Quark by XorTroll, and Goldleaf's USB protocol\n\n");
    printf("Built with\n");
#ifdef _WIN32
    printf("  C99  ·  libusb-1.0  ·  Winsock & Win32 console\n");
#else
    printf("  C99  ·  libusb-1.0  ·  POSIX sockets & termios\n");
#endif
}

static int run_install_perms(void)
{
    printf("Device-access mechanism for this platform: %s\n", perms_mechanism_name());
    if (perms_mechanism() == PERMS_MECHANISM_NONE) {
        printf("Nothing to install here. libusb works without extra setup.\n");
        return 0;
    }
    if (perms_is_installed()) {
        if (perms_mechanism() == PERMS_MECHANISM_WDI) {
            printf("Looks already installed (a matching driver was found).\n");
        } else {
            printf("Looks already installed (a matching rule/hook was found).\n");
        }
        return 0;
    }

#ifdef _WIN32
    if (perms_mechanism() == PERMS_MECHANISM_WDI) {
        printf("Installing the USB driver, a UAC prompt may appear...\n");
        int rc = perms_run_elevated_script(NULL, NULL);
        if (rc == PERMS_ELEVATE_SUCCESS) {
            printf("Driver installed. Unplug and replug your Switch (running Leaflet).\n");
            return 0;
        }
        fprintf(stderr, "Driver install failed: %s\n",
                wdi_install_error_string(wdi_install_last_code()));
        return 1;
    }
#endif

    char err[160];
    const char *path = perms_write_install_script(err, sizeof(err));
    if (!path) {
        fprintf(stderr, "Could not write the install script: %s\n", err);
        return 1;
    }

    if (perms_supports_piped_elevation() && perms_sudo_available()) {
        printf("Wrote %s\nRun it as root, e.g.:\n  sudo sh '%s'\n", path, path);
    } else {
        char hint[512];
        perms_manual_run_hint(path, hint, sizeof(hint));
        printf("Wrote %s\nRun it as root, e.g.:\n  %s\n", path, hint);
        if (!perms_sudo_available())
            printf("(sudo was not found; plain su, not su -, keeps your login identifiable)\n");
    }
    return 0;
}

static int run_test_usb(void)
{
    printf("%s v%s USB self-test\n", QUARK_CLI_NAME, QUARK_CLI_VER_STR);
    printf("Vendor/product filter: %04x:%04x (not required to find a match)\n\n",
           USB_QUARK_VENDOR_ID, USB_QUARK_PRODUCT_ID);

    int count = 0;
    char err[160];
    if (!usb_self_test(&count, err, sizeof(err))) {
        printf("FAILED: %s\n", err);
#ifdef __linux__
        struct stat st;
        if (stat("/dev/bus/usb", &st) != 0) {
            printf("/dev/bus/usb does not exist on this system at all, not even as an\n");
            printf("empty directory. That usually means no USB subsystem is exposed\n");
            printf("here (common in minimal containers), rather than a problem with\n");
            printf("libusb or this build specifically.\n");
            return 0;
        }
#endif
        printf("libusb could not initialize or enumerate devices on this system.\n");
        return 1;
    }

    printf("OK: libusb initialized and enumerated %d USB device%s on this system.\n",
           count, count == 1 ? "" : "s");
    printf("This confirms libusb's init and enumeration path works here, independent\n");
    printf("of whether a Switch running Leaflet is actually attached right now.\n");
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOFBF, 32768);

#ifdef _WIN32
    if (argc == 2 && strcmp(argv[1], "--install-driver-elevated") == 0)
        return wdi_install_run();
    if (argc == 2 && strcmp(argv[1], "--create-autostart-task") == 0)
        return autostart_create_task_elevated();
    if (argc == 2 && strcmp(argv[1], "--remove-autostart-task") == 0)
        return autostart_remove_task_elevated();
#endif
    if (argc == 2 && strcmp(argv[1], "--daemon") == 0)
        return run_daemon();
    if (argc == 2 && strcmp(argv[1], "--install-perms") == 0)
        return run_install_perms();
    if (argc == 2 && strcmp(argv[1], "--test-usb") == 0)
        return run_test_usb();
    if (argc == 2 && (strcmp(argv[1], "--about") == 0 || strcmp(argv[1], "-v") == 0 ||
                      strcmp(argv[1], "--version") == 0)) {
        print_about();
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        print_usage(argv[0]);
        return 0;
    }
    if (argc > 1) {
        print_usage(argv[0]);
        return 1;
    }

    return tui_run();
}
