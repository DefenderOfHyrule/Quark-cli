#include "cf.h"
#include "compat_win.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static cf_special_paths_t s_special_paths = { 0 };
static cf_file_selector_t s_file_selector = { 0 };
static cf_console_id_cb   s_console_id_cb = NULL;

void cf_set_special_paths(const cf_special_paths_t *provider) { s_special_paths = *provider; }
void cf_set_file_selector(const cf_file_selector_t *selector) { s_file_selector = *selector; }
void cf_set_console_id_cb(cf_console_id_cb cb)                { s_console_id_cb = cb; }

void cf_session_init(cf_session_t *s)
{
    memset(s, 0, sizeof(*s));
}

void cf_session_dispose(cf_session_t *s)
{
    if (s->read_file)  { fclose(s->read_file);  s->read_file  = NULL; }
    if (s->write_file) { fclose(s->write_file); s->write_file = NULL; }
    if (s->drives)     { free(s->drives);       s->drives     = NULL; }
}

static bool path_is_file(const char *path, int64_t *size_out)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (size_out) *size_out = (int64_t)st.st_size;
    return true;
}

static bool path_is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void basename_into(const char *path, char *out, size_t outsz)
{
    const char *slash = strrchr(path, '/');
    snprintf(out, outsz, "%s", slash ? slash + 1 : path);
}

static bool is_valid_file_mode(int32_t mode)
{
    return mode == CF_FILE_MODE_READ || mode == CF_FILE_MODE_WRITE || mode == CF_FILE_MODE_APPEND;
}

static bool ensure_drives(cf_session_t *s)
{
    if (!s->drives) s->drives = malloc(sizeof(fs_name_list_t));
    return s->drives != NULL;
}

static void cmd_get_drive_count(cmdblock_t *b, cf_session_t *s)
{
    if (ensure_drives(s)) {
        s->drives->count = 0;
        s->drives_loaded = true;
    }
    cmdblock_response_start(b);
    cmdblock_write32(b, 0);
    cmdblock_response_end(b);
}

static void cmd_get_drive_info(cmdblock_t *b, cf_session_t *s)
{
    if (!ensure_drives(s)) {
        cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
        return;
    }
    if (!s->drives_loaded) {
        fs_list_drives(s->drives);
        s->drives_loaded = true;
    }
    int32_t idx = cmdblock_read32(b);
    if (idx < 0 || idx >= s->drives->count) {
        cmdblock_respond_failure(b, CF_RESULT_INVALID_INDEX);
        return;
    }
    const char *drive_path = s->drives->names[idx];
    char label[FS_NAME_LEN];
    fs_drive_label(drive_path, label, sizeof(label));

    cmdblock_response_start(b);
    cmdblock_write_string(b, label);
    cmdblock_write_string(b, drive_path);
    cmdblock_write64(b, 0);
    cmdblock_write64(b, 0);
    cmdblock_response_end(b);
}

static void cmd_stat_path(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));

    int32_t path_type = CF_PATH_TYPE_INVALID;
    int64_t file_size = 0;
    if (path_is_file(path, &file_size)) path_type = CF_PATH_TYPE_FILE;
    else if (path_is_dir(path))         path_type = CF_PATH_TYPE_DIRECTORY;

    cmdblock_response_start(b);
    cmdblock_write32(b, path_type);
    cmdblock_write64(b, file_size);
    cmdblock_response_end(b);
}

static fs_name_list_t *list_alloc(void) { return malloc(sizeof(fs_name_list_t)); }

static void cmd_get_file_count(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));

    fs_name_list_t *files = list_alloc();
    if (!files) { cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT); return; }
    fs_list_files_in(path, files);

    cmdblock_response_start(b);
    cmdblock_write32(b, files->count);
    cmdblock_response_end(b);
    free(files);
}

static void cmd_get_file(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));
    int32_t idx = cmdblock_read32(b);

    fs_name_list_t *files = list_alloc();
    if (!files) { cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT); return; }
    fs_list_files_in(path, files);
    if (idx < 0 || idx >= files->count) {
        free(files);
        cmdblock_respond_failure(b, CF_RESULT_INVALID_INDEX);
        return;
    }
    cmdblock_response_start(b);
    cmdblock_write_string(b, files->names[idx]);
    cmdblock_response_end(b);
    free(files);
}

static void cmd_get_directory_count(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));

    fs_name_list_t *dirs = list_alloc();
    if (!dirs) { cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT); return; }
    fs_list_dirs_in(path, dirs);

    cmdblock_response_start(b);
    cmdblock_write32(b, dirs->count);
    cmdblock_response_end(b);
    free(dirs);
}

static void cmd_get_directory(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));
    int32_t idx = cmdblock_read32(b);

    fs_name_list_t *dirs = list_alloc();
    if (!dirs) { cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT); return; }
    fs_list_dirs_in(path, dirs);
    if (idx < 0 || idx >= dirs->count) {
        free(dirs);
        cmdblock_respond_failure(b, CF_RESULT_INVALID_INDEX);
        return;
    }
    cmdblock_response_start(b);
    cmdblock_write_string(b, dirs->names[idx]);
    cmdblock_response_end(b);
    free(dirs);
}

static void cmd_start_file(cmdblock_t *b, cf_session_t *s)
{
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));
    int32_t mode = cmdblock_read32(b);

    if (!is_valid_file_mode(mode)) {
        cmdblock_respond_failure(b, CF_RESULT_INVALID_FILE_MODE);
        return;
    }

    if (mode == CF_FILE_MODE_READ) {
        if (s->read_file) fclose(s->read_file);
        s->read_file = fopen(path, "rb");
        if (!s->read_file) {
            cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
            return;
        }
    } else {
        if (s->write_file) fclose(s->write_file);

        int flags = O_CREAT | O_WRONLY | (mode == CF_FILE_MODE_APPEND ? O_APPEND : 0);
        int fd = open(path, flags, 0644);
        if (fd < 0) {
            cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
            return;
        }
        s->write_file = fdopen(fd, mode == CF_FILE_MODE_APPEND ? "ab" : "wb");
        if (!s->write_file) {
            close(fd);
            cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
            return;
        }
    }

    basename_into(path, s->cur_file_name, sizeof(s->cur_file_name));
    s->cur_file_transferred = 0;
    int64_t sz = 0;
    s->cur_file_size = path_is_file(path, &sz) ? sz : 0;
    cmdblock_respond_empty(b);
}

static void cmd_read_file(cmdblock_t *b, cf_session_t *s)
{
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));
    int64_t offset = cmdblock_read64(b);
    int64_t size   = cmdblock_read64(b);

    if (size < 0 || size > 64 * 1024 * 1024) {
        cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
        return;
    }

    unsigned char *data = malloc((size_t)size ? (size_t)size : 1);
    if (!data) { cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT); return; }

    size_t read_n = 0;
    FILE *f = s->read_file;
    bool close_after = false;
    if (!f) {
        f = fopen(path, "rb");
        close_after = true;
    }
    if (!f) {
        free(data);
        cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
        return;
    }

    if (fseeko(f, offset, SEEK_SET) == 0) {
        read_n = fread(data, 1, (size_t)size, f);
    }
    if (close_after) fclose(f);

    s->cur_file_transferred = offset + (int64_t)read_n;
    if (s->on_progress && s->cur_file_size > 0)
        s->on_progress(s->listener_ctx, s->cur_file_name,
                        s->cur_file_transferred, s->cur_file_size);

    cmdblock_response_start(b);
    cmdblock_write64(b, (int64_t)read_n);
    cmdblock_response_end(b);
    cmdblock_send_buffer(b, data, (int)read_n);
    free(data);
}

static void cmd_write_file(cmdblock_t *b, cf_session_t *s)
{
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));
    int64_t size = cmdblock_read64(b);

    if (size < 0 || size > 64 * 1024 * 1024) {
        cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
        return;
    }

    unsigned char *data = malloc((size_t)size ? (size_t)size : 1);
    if (!data) { cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT); return; }
    if (cmdblock_get_buffer(b, data, (int)size) != 0) {
        free(data);
        cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
        return;
    }

    bool close_after = (s->write_file == NULL);
    FILE *f = s->write_file;
    if (!f) {
        int fd = open(path, O_CREAT | O_WRONLY, 0644);
        if (fd >= 0) f = fdopen(fd, "wb");
    }
    if (!f) {
        free(data);
        cmdblock_respond_failure(b, CF_RESULT_EXCEPTION_CAUGHT);
        return;
    }

    fwrite(data, 1, (size_t)size, f);
    if (close_after) fclose(f);
    free(data);

    s->cur_file_transferred += size;
    if (s->on_progress && s->cur_file_size > 0)
        s->on_progress(s->listener_ctx, s->cur_file_name,
                        s->cur_file_transferred, s->cur_file_size);

    cmdblock_response_start(b);
    cmdblock_write64(b, size);
    cmdblock_response_end(b);
}

static void cmd_end_file(cmdblock_t *b, cf_session_t *s)
{
    int32_t mode = cmdblock_read32(b);
    if (!is_valid_file_mode(mode)) {
        cmdblock_respond_failure(b, CF_RESULT_INVALID_FILE_MODE);
        return;
    }
    if (mode == CF_FILE_MODE_READ) {
        if (s->read_file) { fclose(s->read_file); s->read_file = NULL; }
    } else {
        if (s->write_file) { fclose(s->write_file); s->write_file = NULL; }
    }
    if (s->on_idle) s->on_idle(s->listener_ctx);
    cmdblock_respond_empty(b);
}

static void cmd_create(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));
    int32_t path_type = cmdblock_read32(b);

    if (path_type == CF_PATH_TYPE_FILE) {
        int fd = open(path, O_CREAT | O_WRONLY, 0644);
        if (fd >= 0) close(fd);
    } else if (path_type == CF_PATH_TYPE_DIRECTORY) {
        mkdir(path, 0755);
    }
    cmdblock_respond_empty(b);
}

static void cmd_delete(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));
    fs_delete_path(path);
    cmdblock_respond_empty(b);
}

static void cmd_rename(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char wire[CF_PATH_LEN], path[CF_PATH_LEN];
    char wire2[CF_NAME_LEN], new_name[CF_NAME_LEN];
    cmdblock_read_string(b, wire, sizeof(wire));
    fs_denormalize_path(wire, path, sizeof(path));
    cmdblock_read_string(b, wire2, sizeof(wire2));
    fs_denormalize_path(wire2, new_name, sizeof(new_name));

    char new_path[CF_PATH_LEN];
    const char *slash = strrchr(path, '/');
    if (slash) {
        size_t dir_len = (size_t)(slash - path);
        if (dir_len >= sizeof(new_path)) dir_len = sizeof(new_path) - 1;
        memcpy(new_path, path, dir_len);
        new_path[dir_len] = '\0';
        snprintf(new_path + dir_len, sizeof(new_path) - dir_len, "/%s", new_name);
    } else {
        snprintf(new_path, sizeof(new_path), "%s", new_name);
    }
    rename(path, new_path);
    cmdblock_respond_empty(b);
}

static void cmd_get_special_path_count(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    int count = s_special_paths.count ? s_special_paths.count(s_special_paths.ctx) : 0;
    cmdblock_response_start(b);
    cmdblock_write32(b, count);
    cmdblock_response_end(b);
}

static void cmd_get_special_path(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    int32_t idx = cmdblock_read32(b);
    char name[CF_NAME_LEN] = { 0 }, path[CF_PATH_LEN] = { 0 };
    bool ok = s_special_paths.get &&
              s_special_paths.get(s_special_paths.ctx, idx, name, sizeof(name), path, sizeof(path));
    if (!ok) {
        cmdblock_respond_failure(b, CF_RESULT_INVALID_INDEX);
        return;
    }
    char wire_path[CF_PATH_LEN];
    fs_normalize_path(path, wire_path, sizeof(wire_path));

    cmdblock_response_start(b);
    cmdblock_write_string(b, name);
    cmdblock_write_string(b, wire_path);
    cmdblock_response_end(b);
}

static void cmd_select_file(cmdblock_t *b, cf_session_t *s)
{
    (void)s;
    char path[CF_PATH_LEN];
    bool ok = s_file_selector.select && s_file_selector.select(s_file_selector.ctx, path, sizeof(path));
    if (!ok) {
        cmdblock_respond_failure(b, CF_RESULT_SELECTION_CANCELLED);
        return;
    }
    char wire_path[CF_PATH_LEN];
    fs_normalize_path(path, wire_path, sizeof(wire_path));

    cmdblock_response_start(b);
    cmdblock_write_string(b, wire_path);
    cmdblock_response_end(b);
}

static void cmd_announce_console_id(cmdblock_t *b, cf_session_t *s)
{
    char announced[64];
    cmdblock_read_string(b, announced, sizeof(announced));
    if (announced[0]) {
        char old_id[64];
        snprintf(old_id, sizeof(old_id), "%s", s->console_id[0] ? s->console_id : announced);
        snprintf(s->console_id, sizeof(s->console_id), "%s", announced);
        if (s_console_id_cb) s_console_id_cb(old_id, announced);
    }
    cmdblock_respond_empty(b);
}

bool cf_dispatch(int32_t cmd_id, cmdblock_t *b, cf_session_t *s)
{
    switch (cmd_id) {
        case 1:  cmd_get_drive_count(b, s);        return true;
        case 2:  cmd_get_drive_info(b, s);         return true;
        case 3:  cmd_stat_path(b, s);               return true;
        case 4:  cmd_get_file_count(b, s);          return true;
        case 5:  cmd_get_file(b, s);                return true;
        case 6:  cmd_get_directory_count(b, s);     return true;
        case 7:  cmd_get_directory(b, s);           return true;
        case 8:  cmd_start_file(b, s);              return true;
        case 9:  cmd_read_file(b, s);                return true;
        case 10: cmd_write_file(b, s);               return true;
        case 11: cmd_end_file(b, s);                 return true;
        case 12: cmd_create(b, s);                   return true;
        case 13: cmd_delete(b, s);                   return true;
        case 14: cmd_rename(b, s);                   return true;
        case 15: cmd_get_special_path_count(b, s);  return true;
        case 16: cmd_get_special_path(b, s);        return true;
        case 17: cmd_select_file(b, s);              return true;
        case 18: cmd_announce_console_id(b, s);     return true;
        default: return false;
    }
}
