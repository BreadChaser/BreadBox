#pragma once
/* The Controls screen (overlays/controls_diagram): a system fills the request (its backend, its model and the table of its
 * own functions) and opens it. true: the app is closing. show_game: opened from the pause card, so the paused game stays on
 * the top screen. */
#include <stdbool.h>
#include "controls_services.h"
bool bb_controls_screen_open(bb_controls_diagram_request *request, bool show_game);
