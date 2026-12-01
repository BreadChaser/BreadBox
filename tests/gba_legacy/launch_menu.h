#pragma once
#include <stdbool.h>
void launch_menu_open(void);
void launch_menu_release(void);
void launch_menu_end(void);
void launch_card_frame(void);
unsigned launch_card_frames(void);
unsigned launch_menu_shelf_alive(void);
unsigned launch_menu_shelf_builds(void);
void launch_menu_reset_counts(void);
/* app/ui/scene.c's builder guard; weak so this test also links against a scene.c without it (it then fails). */
extern bool scene_menu_may_build(const char *what) __attribute__((weak));
extern unsigned scene_menu_refusals(void) __attribute__((weak));
