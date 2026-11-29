#ifdef _WIN32
#include "net_compat.h"

#include <stdio.h>

static bool g_started = false;

bool net_compat_startup(void)
{
    if (g_started) return true;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    g_started = true;
    return true;
}

void net_compat_shutdown(void)
{
    if (!g_started) return;
    WSACleanup();
    g_started = false;
}

void net_compat_close(quark_sock_t s)
{
    closesocket(s);
}

void net_compat_strerror(char *buf, size_t bufsz)
{
    int err = WSAGetLastError();
    DWORD n = FormatMessageA(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL, (DWORD)err, 0, buf, (DWORD)bufsz, NULL);
    if (n == 0) {
        snprintf(buf, bufsz, "winsock error %d", err);
        return;
    }
    while (n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n')) buf[--n] = '\0';
}

#endif
