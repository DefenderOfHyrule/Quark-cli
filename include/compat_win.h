#ifndef COMPAT_WIN_H
#define COMPAT_WIN_H

#ifdef _WIN32

#include <direct.h>
#include <stdio.h>
#include <time.h>
#include <windows.h>

#define mkdir(path, mode) _mkdir(path)
#define fseeko(f, o, w)   _fseeki64((f), (long long)(o), (w))
#define ftello(f)         _ftelli64(f)

static __inline int usleep(unsigned int usec)
{
    Sleep((DWORD)(usec / 1000));
    return 0;
}

static __inline struct tm *localtime_r(const time_t *t, struct tm *out)
{
    struct tm *r = localtime(t);
    if (r) *out = *r;
    return r ? out : NULL;
}

#endif
#endif
