#ifdef __linux__

#  define _XOPEN_SOURCE 700
#endif

#ifdef __APPLE__

#  define _DARWIN_C_SOURCE 1
#endif

#include "fs_helper.h"
#include "compat_win.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#  define FS_USE_WIN_DRIVES 1
#else
#  include <errno.h>
#  include <ftw.h>
#  include <unistd.h>
#  if defined(__linux__)
#    define FS_USE_PROC_MOUNTS 1
#  else
#    define FS_USE_GETMNTINFO 1
#    include <sys/types.h>
#    include <sys/param.h>
#    include <sys/mount.h>
#    ifdef __NetBSD__
#      include <sys/statvfs.h>
       typedef struct statvfs FS_MNT_T;
#    else
#      include <sys/ucred.h>
       typedef struct statfs FS_MNT_T;
#    endif
#  endif
#endif

static char s_home[FS_PATH_LEN] = { 0 };

const char *fs_home_path(void)
{
    if (s_home[0]) return s_home;
    const char *h = getenv("HOME");
#ifdef _WIN32
    if (!h || !h[0]) h = getenv("USERPROFILE");
    if (!h || !h[0]) h = "C:/";
#else
    if (!h || !h[0]) h = "/";
#endif
    snprintf(s_home, sizeof(s_home), "%s", h);
    return s_home;
}

static void add_entry(fs_name_list_t *out, const char *s)
{
    if (out->count >= FS_MAX_ENTRIES) return;
    snprintf(out->names[out->count], FS_NAME_LEN, "%s", s);
    out->count++;
}

static int already_present(const fs_name_list_t *out, const char *s)
{
    for (int i = 0; i < out->count; i++)
        if (strcmp(out->names[i], s) == 0) return 1;
    return 0;
}

int fs_list_drives(fs_name_list_t *out)
{
    out->count = 0;
    add_entry(out, fs_home_path());

#if defined(FS_USE_PROC_MOUNTS)
    FILE *f = fopen("/proc/mounts", "r");
    if (f) {
        char line[1024];
        while (fgets(line, sizeof(line), f)) {
            char src[512], mnt[512];
            if (sscanf(line, "%511s %511s", src, mnt) != 2) continue;
            if (strncmp(src, "/dev/", 5) != 0) continue;
            if (!already_present(out, mnt))
                add_entry(out, mnt);
        }
        fclose(f);
    }
#elif defined(FS_USE_GETMNTINFO)
    FS_MNT_T *mnts = NULL;
    int n = getmntinfo(&mnts, MNT_NOWAIT);
    for (int i = 0; i < n; i++) {
        if (strncmp(mnts[i].f_mntfromname, "/dev/", 5) != 0) continue;
        if (!already_present(out, mnts[i].f_mntonname))
            add_entry(out, mnts[i].f_mntonname);
    }
#elif defined(FS_USE_WIN_DRIVES)
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26 && out->count < FS_MAX_ENTRIES; i++) {
        if (!(mask & (1u << i))) continue;
        char root[4];
        root[0] = (char)('A' + i);
        root[1] = ':';
        root[2] = '\\';
        root[3] = '\0';
        UINT type = GetDriveTypeA(root);
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_REMOTE)
            continue;
        char path[8];
        snprintf(path, sizeof(path), "%c:/", root[0]);
        if (!already_present(out, path))
            add_entry(out, path);
    }
#endif

    return out->count;
}

void fs_drive_label(const char *drive, char *buf, size_t bufsz)
{
    if (strcmp(drive, fs_home_path()) == 0) {
        snprintf(buf, bufsz, "Home directory");
        return;
    }
    if (strcmp(drive, "/") == 0) {
        snprintf(buf, bufsz, "Root directory");
        return;
    }

    char tmp[FS_PATH_LEN];
    snprintf(tmp, sizeof(tmp), "%s", drive);
    size_t len = strlen(tmp);
    while (len > 0 && tmp[len - 1] == '/') tmp[--len] = '\0';

    const char *slash = strrchr(tmp, '/');
    const char *name = slash ? slash + 1 : tmp;
    if (name[0])
        snprintf(buf, bufsz, "%s", name);
    else
        snprintf(buf, bufsz, "Drive (%s)", drive);
}

static int list_dir_filtered(const char *path, fs_name_list_t *out, int want_dirs)
{
    out->count = 0;
    DIR *d = opendir(path);
    if (!d) return 0;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;

        int is_dir = 0;
#ifdef DT_DIR
        if (ent->d_type == DT_DIR) is_dir = 1;
        else if (ent->d_type == DT_UNKNOWN)
#endif
        {
            char full[FS_PATH_LEN];
            snprintf(full, sizeof(full), "%s/%s", path, ent->d_name);
            struct stat st;
            if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) is_dir = 1;
        }

        if (is_dir == want_dirs)
            add_entry(out, ent->d_name);
    }
    closedir(d);
    return out->count;
}

int fs_list_files_in(const char *path, fs_name_list_t *out)
{
    return list_dir_filtered(path, out, 0);
}

int fs_list_dirs_in(const char *path, fs_name_list_t *out)
{
    return list_dir_filtered(path, out, 1);
}

void fs_normalize_path(const char *in, char *out, size_t outsz)
{
    size_t i = 0;
    for (; in[i] && i + 1 < outsz; i++)
        out[i] = (in[i] == '\\') ? '/' : in[i];
    out[i] = '\0';
}

void fs_denormalize_path(const char *in, char *out, size_t outsz)
{
    snprintf(out, outsz, "%s", in);
}

#ifdef _WIN32

static void win_remove_tree(const char *path)
{
    char pattern[FS_PATH_LEN];
    snprintf(pattern, sizeof(pattern), "%s\\*", path);

    WIN32_FIND_DATAA ffd;
    HANDLE h = FindFirstFileA(pattern, &ffd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (strcmp(ffd.cFileName, ".") == 0 || strcmp(ffd.cFileName, "..") == 0)
            continue;
        char child[FS_PATH_LEN];
        snprintf(child, sizeof(child), "%s\\%s", path, ffd.cFileName);
        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            win_remove_tree(child);
        else
            DeleteFileA(child);
    } while (FindNextFileA(h, &ffd));
    FindClose(h);
    RemoveDirectoryA(path);
}

void fs_delete_path(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return;

    if (S_ISDIR(st.st_mode)) {
        win_remove_tree(path);
    } else {
        remove(path);
    }
}

#else

static int nftw_remove_cb(const char *fpath, const struct stat *sb,
                           int typeflag, struct FTW *ftwbuf)
{
    (void)sb; (void)typeflag; (void)ftwbuf;
    return remove(fpath);
}

void fs_delete_path(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return;

    if (S_ISDIR(st.st_mode)) {
        nftw(path, nftw_remove_cb, 32, FTW_DEPTH | FTW_PHYS);
    } else {
        remove(path);
    }
}

#endif
