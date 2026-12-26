#pragma once
#include "gba_settings.h"
#include "gba_touch.h"
#include "config_scope.h"

typedef struct {
 GbaSettings picture;
 gba_touch_config touch;
 unsigned picture_mask, touch_mask;
 int dim;
} gba_settings_values;
typedef struct {
 gba_settings_values system, game;
 bb_scope_read system_read, game_read;
 char path[512];
} gba_settings_snapshot;
/* Read into private storage on any thread, then publish on the UI thread. */
void gba_settings_snapshot_read(gba_settings_snapshot *, const char *identity, const char *folder);
void gba_settings_snapshot_apply(const gba_settings_snapshot *, bool game);
