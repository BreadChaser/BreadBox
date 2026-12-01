#pragma once
#include "stubs.h"
bool theme_is_room(void); const theme_t *theme(void); const theme_room_t *theme_room(const theme_t *t); u32 theme_alpha(u32 c, float a);
u32 theme_row(const theme_t *t, int row, int alpha);
void ui_card_paper(paper_t *p); float ui_card_tilt(void);
