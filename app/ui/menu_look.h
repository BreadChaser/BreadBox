#pragma once
#include <stdbool.h>

typedef enum {
 MENU_LOOK_PREVIEW,   // the picker may still return to its original Room
 MENU_LOOK_SELECT,    // use this preference on subsequent starts
 MENU_LOOK_RESUME,    // boot, return from a game, or leave the picker without saving
} menu_look_mode;

// The menu owns the GPU. A rejected selection leaves the active look and its preference in place.
// If the active Room can't be restored, use Simple for this session.
bool menu_look_apply(int index, menu_look_mode mode);
void menu_look_room_notice(void);
