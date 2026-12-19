#pragma once
#include "ui_pause.h"

#include "ui_prose.h"   /* ui_wrap_kept_t: the kept breaks (ui.c wraps, ui_prose.c keeps them: a frame that draws the same words measures nothing) */
#define wrap_text ui_wrap_text
typedef struct { u32 paper, edge, ink, soft, rule, lines, stamp, blue, green, focus_icon, dark; float dim_opacity; u32 wall, light; } paper_t;
typedef struct { char label[256], value[256]; float lx, lsize, vx, vsize, vw; const char *full; } card_fit_t;   /* full: the whole label, before it is fitted */
void ui_card_paper(paper_t *paper);
void ui_card_paper_chosen(paper_t *paper);   /* Customize > Paper: the chosen paper's colours over the room's (nothing while the theme's own paper is in use) */
void ui_card_fit(const ui_card_row_t *row, float lift, card_fit_t *fit);
u32 ui_card_tone(const paper_t *paper, int tone);
float ui_card_frame_step(flist_t *f);
float ui_card_progress(void);
bool ui_card_take_notice_calm(void);
void ui_card_icon(int icon, float x, float y, u32 ink, u32 paper);

void ui_card_update_body(flist_t *f, int sel, int n);
u32 ui_card_input_body(const flist_t *f, int n, int *sel, u32 keys);
void ui_card_draw_body(const flist_t *f, int n, int sel, void (*row)(int, void *, ui_card_row_t *),
                       void *ud, const ui_card_t *card);
