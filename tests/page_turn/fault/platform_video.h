#pragma once
#include "stubs.h"
void video_present_vsync(bool show_game, void (*draw_top)(void *), void (*draw_bottom)(void *), void *ud);
extern void (*video_pre_draw)(void);
void video_gpu_idle(void);
u32 *video_menu_bottom_pixels(void);
