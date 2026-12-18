// Per-game settings files (gamecfg.c)
#pragma once
#include <stdbool.h>

// gamecfg.c - per-game settings (sdmc:/3ds/PSX3D/games/<game>.ini)
void gamecfg_load(const char *game);
void gamecfg_open(const char *game);
void gamecfg_end(void);
bool gamecfg_read_failed(void);
bool gamecfg_can_start_over(void);
bool gamecfg_start_over(void);
bool gamecfg_reset(void);
void gamecfg_unset(const char *key);
void gamecfg_batch_begin(void);   /* changes until the matching end are written once, as one action (they nest) */
void gamecfg_batch_end(void);
const char *gamecfg_get(const char *key);
int gamecfg_int(const char *key, int def);
void gamecfg_set(const char *key, const char *value);
void gamecfg_set_int(const char *key, int v);
/* A change of the settings file at path is queued or being written, or an open batch holds changes (folder builds). */
bool gamecfg_write_pending(const char *path);
