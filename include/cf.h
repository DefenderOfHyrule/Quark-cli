#ifndef CF_H
#define CF_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "cmdblock.h"
#include "fs_helper.h"

#define CF_RESULT_EXCEPTION_CAUGHT    0xBAF1
#define CF_RESULT_INVALID_INDEX       0xBAF2
#define CF_RESULT_INVALID_FILE_MODE   0xBAF3
#define CF_RESULT_SELECTION_CANCELLED 0xBAF4

#define CF_PATH_TYPE_INVALID   0
#define CF_PATH_TYPE_FILE      1
#define CF_PATH_TYPE_DIRECTORY 2

#define CF_FILE_MODE_READ   1
#define CF_FILE_MODE_WRITE  2
#define CF_FILE_MODE_APPEND 3

#define CF_NAME_LEN 512
#define CF_PATH_LEN FS_PATH_LEN

typedef void (*cf_progress_cb)(void *ctx, const char *file_name,
                                int64_t transferred, int64_t total);
typedef void (*cf_idle_cb)(void *ctx);

typedef struct {
    FILE   *read_file;
    FILE   *write_file;
    int64_t cur_file_size;
    int64_t cur_file_transferred;
    char    cur_file_name[CF_NAME_LEN];

    fs_name_list_t *drives;
    bool            drives_loaded;

    cf_progress_cb on_progress;
    cf_idle_cb     on_idle;
    void          *listener_ctx;

    char console_id[64];
} cf_session_t;

void cf_session_init(cf_session_t *s);
void cf_session_dispose(cf_session_t *s);

typedef struct {
    int  (*count)(void *ctx);
    bool (*get)(void *ctx, int idx, char *name, size_t name_sz,
                char *path, size_t path_sz);
    void *ctx;
} cf_special_paths_t;
void cf_set_special_paths(const cf_special_paths_t *provider);

typedef struct {
    bool (*select)(void *ctx, char *path, size_t path_sz);
    void *ctx;
} cf_file_selector_t;
void cf_set_file_selector(const cf_file_selector_t *selector);

typedef void (*cf_console_id_cb)(const char *old_id, const char *new_id);
void cf_set_console_id_cb(cf_console_id_cb cb);

bool cf_dispatch(int32_t cmd_id, cmdblock_t *b, cf_session_t *s);

#endif
