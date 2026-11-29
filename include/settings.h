#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stddef.h>

#define SETTINGS_MAX_PATHS 64
#define SETTINGS_NAME_LEN  128
#define SETTINGS_PATH_LEN  1024

typedef struct {
    char name[SETTINGS_NAME_LEN];
    char path[SETTINGS_PATH_LEN];
} content_path_t;

typedef struct {
    content_path_t paths[SETTINGS_MAX_PATHS];
    int  num_paths;

    bool tcp_enabled;
    int  tcp_port;
    bool launch_on_boot;
} settings_t;

const char *settings_config_dir(void);

void settings_load(settings_t *s);
void settings_save(const settings_t *s);

bool settings_add_path(settings_t *s, const char *name, const char *path);
void settings_remove_path(settings_t *s, int idx);

#endif
