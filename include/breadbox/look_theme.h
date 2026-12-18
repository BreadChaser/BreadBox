// Presentation identity; saved IDs remain owned by theme.c.
#pragma once
#include <stdbool.h>

enum { BB_LOOK_ROOM, BB_LOOK_PSX3D, BB_LOOK_SIMPLE, BB_LOOK_COUNT };
typedef struct {
 const char *name, *saved_id;
 bool artwork, display_font;
 float anim_scale;   /* menu animation time scale: 1 as designed, 0 none (things change at once) */
} bb_look;
const bb_look *theme_look_get(int look);
int theme_look(void);
bool theme_is_room(void);
float theme_anim_scale(void);         /* the look in use's anim_scale */
int theme_saved_index(void);          /* the preference even during a preview or a session fallback */
void theme_show(int theme_index);     /* change the active palette without changing the preference */
void theme_select(int theme_index);   /* one of theme_get()'s themes: the Room's lighting or a list look */
void theme_select_look(int look);     /* that look's first theme */
