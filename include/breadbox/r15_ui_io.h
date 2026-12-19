#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Portable text flags translated to C2D_AlignCenter / C2D_WithColor by the app bridge. */
enum {
 BB_R15_ALIGN_CENTER = 1u << 0,
 BB_R15_WITH_COLOR   = 1u << 1,
};

typedef struct {
 uint32_t color;
 float blend;
} bb_r15_tint;

typedef struct {
 void (*draw_rect)(float x, float y, float z, float w, float h, uint32_t color);
 void (*draw_circle)(float x, float y, float z, float r, uint32_t color);
 void (*draw_image)(const void *c2d_img, float x, float y, float z,
                    const bb_r15_tint *tint, float sx, float sy);
 void (*text_ex)(const void *font, float x, float y, float size,
                 uint32_t color, uint32_t flags, const char *s);
 float (*text_width)(const void *font, float size, const char *s);
 const char *(*fit)(const char *s, float size, float width);
 const char *(*fit_ex)(const void *font, const char *s, float size,
                       float min_size, float width, float *out_size);
 void (*icon_draw)(int icon_id, float cx, float cy, float size,
                   uint32_t fg, uint32_t bg);
 int (*icon_to_ui)(int r15_icon);
 float (*face_baseline)(int face);
 const void *(*title_font)(void);
 const void *(*body_font)(void);
 float (*body_scale)(void);
 int (*rail_side)(void);
 int (*rail_labels)(void);
 int (*doodle_pencil_shown)(void);   /* 1 while the shown page's pencil draws (doodle.h): headers and pills clear it */
 int (*button_style)(void);          /* -1 = theme default, 0 = Hand-drawn, 1 = Clean */
} bb_r15_ui_io;

void bb_r15_ui_bind(void);
bool bb_r15_ui_ready(void);   /* bound: the first startup frames draw before this, and must not use the R15 screens */
