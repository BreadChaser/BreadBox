#pragma once
#include <stdbool.h>

// Visit disc paths from a PS1 .cue or .m3u. Returns true if a visitor stops.
// Called on the menu or launch thread before opening the game.
bool ps1_list_each(const char *list, bool (*visit)(const char *path, void *ctx), void *ctx);
