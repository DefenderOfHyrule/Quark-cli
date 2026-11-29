#ifndef FS_HELPER_H
#define FS_HELPER_H

#include <stddef.h>

#define FS_MAX_ENTRIES 8192
#define FS_NAME_LEN    512
#define FS_PATH_LEN    2048

typedef struct {
    char names[FS_MAX_ENTRIES][FS_NAME_LEN];
    int  count;
} fs_name_list_t;

const char *fs_home_path(void);

int fs_list_drives(fs_name_list_t *out);

void fs_drive_label(const char *drive, char *buf, size_t bufsz);

int fs_list_files_in(const char *path, fs_name_list_t *out);
int fs_list_dirs_in(const char *path, fs_name_list_t *out);

void fs_normalize_path(const char *in, char *out, size_t outsz);

void fs_denormalize_path(const char *in, char *out, size_t outsz);

void fs_delete_path(const char *path);

#endif
