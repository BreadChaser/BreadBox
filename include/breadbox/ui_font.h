#pragma once
#include <stdint.h>
// Where the loaded fonts' letters stand (app/ui/ui_font.c). citro2d draws every font in a 30 px cell from the y it
// is given; the baseline inside that cell belongs to the font: Nintendo's system font (per region), an emulator's
// replacement, the romfs title font. ui_style.h's UI_PAPER_TOP / UI_FONT_BASELINE read it from here.
// No citro2d types: the style tokens include this from host tests too.
enum { UI_FACE_SYSTEM, UI_FACE_TITLE, UI_FACE_BODY };
// The face's baseline in its 30 px cell: the bottom of its flat letters (measured from the glyph sheet at first use,
// else the font's own baselinePos).
float ui_face_baseline(int face);
// Scale multiplier for UI_FACE_BODY relative to system-font scale (1.0 when system font is active).
float ui_face_body_scale(void);
// The face every UI label draws in: the theme's body font (NULL when it is Clean: the system font). Scales *size and
// moves *y so a line keeps its baseline; returns the font for ui_text_ex / ui_text_width.
const void *ui_face_body_place(float *size, float *y);
// The body face and its generation, for text measured once and kept (a font change makes it stale).
const void *ui_face_body_key(uint32_t *gen);
// Monotonic body-font generation counter (weak: 0 when theme_assets is not linked).
extern uint32_t theme_assets_font_gen(void) __attribute__((weak));
static inline uint32_t ui_face_font_gen(const void *font)
{
 return (font && theme_assets_font_gen) ? theme_assets_font_gen() : 0u;
}
// Write the measured metrics of both faces to the log (dev switch only; dev_init).
void ui_font_log(void);
