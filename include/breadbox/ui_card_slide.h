#pragma once
#include "ui_list.h"
#include "ui_style.h"

float ui_room_card_height(int count);
float ui_room_card_scroll_limit(int count);
float ui_room_card_target(int selected, int count);
void ui_room_card_slide(flist_t *card, float target, float dt);
float ui_room_card_keep(float scroll, int selected);
void ui_room_card_follow(flist_t *card, int selected, int count, float dt);
void ui_room_card_visible(float scroll, int count, int *first, int *last);
int ui_room_card_focus(float scroll, int count, int selected);
bool ui_room_card_row_whole(float scroll, float offset, int row);

/* Inverse of the paper's shared tilt, in bottom-screen coordinates. */
static inline void ui_room_card_unturn(float *x,float *y)
{
 const float mx=UI_CARD_X+UI_CARD_W/2.0f,my=UI_CARD_Y+UI_CARD_H/2.0f;
 const float dx=*x-mx,dy=*y-my,a=-UI_CARD_TILT;
 *x=mx+dx*cosf(a)-dy*sinf(a);
 *y=my+dx*sinf(a)+dy*cosf(a);
}
