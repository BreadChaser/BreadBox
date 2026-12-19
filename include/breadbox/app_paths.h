// The app's folders on the SD card and the path buffer size
#pragma once
#include "app_policy.h"
#include "bb_paths.h"   // where files live; the names below are kept for the pinned PlayStation code and host tests

// BB_VERSION and BB_BUILD come from apps/breadbox/version.h (app_policy.h).
#define PSX3D_DIR      BBP_ROOT
#define PSX3D_BIOS_DIR BBP_BIOS_DIR
#define PSX3D_SAVE_DIR BBP_SAVES_DIR
#define PSX3D_STATE_DIR BBP_STATES_DIR
#define PSX3D_CONFIG   BBP_CONFIG_FILE
#define PSX3D_LOG      BBP_LOG_FILE

#define PATH_LEN 512
