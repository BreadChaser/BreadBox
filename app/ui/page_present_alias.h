/* The main menu and the shelf present their frames through the page turn while their source keeps its video_present_vsync
 * calls (the test-hook patches name those lines in their context). Host builds count the turn at the same call. */
#pragma once
#include "page_turn.h"
#ifdef __3DS__
#define video_present_vsync ui_page_present
#else
#define video_present_vsync(game, top, bottom, ud) (page_turn_host_frame((const void *)(bottom)), video_present_vsync(game, top, bottom, ud))
#endif
