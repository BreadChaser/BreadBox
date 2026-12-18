// Menu backdrops: the room style's (scene.c). Call only from menu draw callbacks.
#pragma once
#include <stdbool.h>
void scene_draw(bool bottom);
// False while a game holds the menu's memory (bb_session_active): the menu's
// textures, atlases and scenes are not made again until the game ends.
bool scene_menu_may_build(const char *what);
unsigned scene_menu_refusals(void);   // builds refused so far (tests, the dev remote)
