#include "settings.h"
#include "tcp_transport.h"
#include "compat_win.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char s_config_dir[SETTINGS_PATH_LEN] = { 0 };

static void mkdir_p(const char *path)
{
    char buf[SETTINGS_PATH_LEN];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(buf, 0755);
            *p = '/';
        }
    }
    mkdir(buf, 0755);
}

const char *settings_config_dir(void)
{
    if (s_config_dir[0]) return s_config_dir;

#ifdef _WIN32
    const char *appdata = getenv("APPDATA");
    if (!appdata || !appdata[0]) appdata = ".";
    snprintf(s_config_dir, sizeof(s_config_dir), "%s/quark-cli", appdata);
#elif defined(__APPLE__)
    const char *h = getenv("HOME");
    if (!h) h = "/tmp";
    snprintf(s_config_dir, sizeof(s_config_dir),
             "%s/Library/Application Support/quark-cli", h);
#else
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) {
        snprintf(s_config_dir, sizeof(s_config_dir), "%s/quark-cli", xdg);
    } else {
        const char *h = getenv("HOME");
        if (!h) h = "/tmp";
        snprintf(s_config_dir, sizeof(s_config_dir), "%s/.config/quark-cli", h);
    }
#endif
    mkdir_p(s_config_dir);
    return s_config_dir;
}

static void settings_path(char *buf, size_t bufsz)
{

    snprintf(buf, bufsz, "%s/quark-cli-config.json", settings_config_dir());
}

static bool json_find_bool(const char *json, const char *key)
{
    char needle[64];
    snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = strstr(json, needle);
    if (!p) return false;
    p += strlen(needle);
    while (*p && (*p == ' ' || *p == ':' || *p == '\n' || *p == '\r')) p++;
    return strncmp(p, "true", 4) == 0;
}

static int json_find_int(const char *json, const char *key, int fallback)
{
    char needle[64];
    snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = strstr(json, needle);
    if (!p) return fallback;
    p += strlen(needle);
    while (*p && (*p == ' ' || *p == ':' || *p == '\n' || *p == '\r')) p++;
    if (*p != '-' && (*p < '0' || *p > '9')) return fallback;
    return atoi(p);
}

static const char *json_find_string(const char *json, const char *key, const char **end)
{
    char needle[SETTINGS_NAME_LEN + 4];
    snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = strstr(json, needle);
    if (!p) return NULL;
    p += strlen(needle);
    while (*p && (*p == ' ' || *p == ':' || *p == '\n' || *p == '\r')) p++;
    if (*p != '"') return NULL;
    p++;
    const char *s = p;
    while (*p && *p != '"') {
        if (*p == '\\') p++;
        if (*p) p++;
    }
    if (end) *end = p;
    return s;
}

static void json_copy_string(const char *json, const char *key, char *buf, size_t bufsz)
{
    buf[0] = '\0';
    const char *end;
    const char *s = json_find_string(json, key, &end);
    if (!s) return;
    size_t len = (size_t)(end - s);
    if (len >= bufsz) len = bufsz - 1;

    size_t out = 0;
    for (size_t i = 0; i < len && out < bufsz - 1; i++) {
        if (s[i] == '\\' && i + 1 < len) {
            i++;
            buf[out++] = (s[i] == 'n') ? '\n' : (s[i] == 't') ? '\t' : s[i];
        } else {
            buf[out++] = s[i];
        }
    }
    buf[out] = '\0';
}

static void json_write_escaped(FILE *f, const char *val)
{
    for (const char *p = val; *p; p++) {
        if (*p == '"')       fputs("\\\"", f);
        else if (*p == '\\') fputs("\\\\", f);
        else if (*p == '\n') fputs("\\n", f);
        else                 fputc(*p, f);
    }
}

void settings_load(settings_t *s)
{
    memset(s, 0, sizeof(*s));
    s->tcp_enabled    = true;
    s->tcp_port       = TCP_QUARK_DEFAULT_PORT;
    s->launch_on_boot = false;

    char path[SETTINGS_PATH_LEN + 32];
    settings_path(path, sizeof(path));

    FILE *f = fopen(path, "r");
    if (!f) return;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 1024 * 256) { fclose(f); return; }

    char *buf = malloc((size_t)(sz + 1));
    if (!buf) { fclose(f); return; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);

    s->tcp_enabled    = json_find_bool(buf, "tcp_enabled");
    s->tcp_port       = json_find_int(buf, "tcp_port", TCP_QUARK_DEFAULT_PORT);
    s->launch_on_boot = json_find_bool(buf, "launch_on_boot");

    const char *arr = strstr(buf, "\"content_paths\"");
    if (arr) {
        arr = strchr(arr, '[');
        while (arr && *arr && *arr != ']' && s->num_paths < SETTINGS_MAX_PATHS) {
            const char *obj = strchr(arr, '{');
            if (!obj) break;
            const char *obj_end = strchr(obj, '}');
            if (!obj_end) break;

            size_t obj_len = (size_t)(obj_end - obj) + 2;
            char *tmp = malloc(obj_len + 1);
            if (!tmp) break;
            memcpy(tmp, obj, obj_len);
            tmp[obj_len] = '\0';

            content_path_t *cp = &s->paths[s->num_paths];
            json_copy_string(tmp, "name", cp->name, sizeof(cp->name));
            json_copy_string(tmp, "path", cp->path, sizeof(cp->path));
            free(tmp);

            if (cp->name[0] && cp->path[0]) s->num_paths++;
            arr = obj_end + 1;
        }
    }

    free(buf);
}

void settings_save(const settings_t *s)
{
    char path[SETTINGS_PATH_LEN + 32];
    settings_path(path, sizeof(path));

    FILE *f = fopen(path, "w");
    if (!f) return;

    fprintf(f, "{\n");
    fprintf(f, "  \"tcp_enabled\": %s,\n", s->tcp_enabled ? "true" : "false");
    fprintf(f, "  \"tcp_port\": %d,\n", s->tcp_port);
    fprintf(f, "  \"launch_on_boot\": %s,\n", s->launch_on_boot ? "true" : "false");
    fprintf(f, "  \"content_paths\": [\n");
    for (int i = 0; i < s->num_paths; i++) {
        fprintf(f, "    {\"name\": \"");
        json_write_escaped(f, s->paths[i].name);
        fprintf(f, "\", \"path\": \"");
        json_write_escaped(f, s->paths[i].path);
        fprintf(f, "\"}%s\n", (i < s->num_paths - 1) ? "," : "");
    }
    fprintf(f, "  ]\n");
    fprintf(f, "}\n");
    fclose(f);
}

bool settings_add_path(settings_t *s, const char *name, const char *path)
{
    for (int i = 0; i < s->num_paths; i++) {
        if (strcmp(s->paths[i].path, path) == 0) {
            snprintf(s->paths[i].name, sizeof(s->paths[i].name), "%s", name);
            return true;
        }
    }
    if (s->num_paths >= SETTINGS_MAX_PATHS) return false;
    content_path_t *cp = &s->paths[s->num_paths++];
    snprintf(cp->name, sizeof(cp->name), "%s", name);
    snprintf(cp->path, sizeof(cp->path), "%s", path);
    return true;
}

void settings_remove_path(settings_t *s, int idx)
{
    if (idx < 0 || idx >= s->num_paths) return;
    for (int i = idx; i < s->num_paths - 1; i++)
        s->paths[i] = s->paths[i + 1];
    s->num_paths--;
}
