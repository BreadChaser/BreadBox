/* Drawing the page curl (page_curl_draw.c), for page_turn.c only. */
#pragma once
#include <citro2d.h>
#include "page_turn.h"

/* The sheet that curls and how its back looks: decided by page_turn.c from the look. The sheet is a w x h
 * rectangle whose top-left is (x0, y0) on the touch screen before it is turned by `tilt` about its middle (the Room's
 * notebook card lies a little turned on the desk). Everything is in that sheet's own frame. */
typedef struct {
 float x0, y0, w, h, tilt;
 float radius;              /* the roll at the fold; 0: a sharp fold */
 u32 back;                  /* the back's shade: the sheet's own paper (from its picture) times this colour */
 u32 back_solid;            /* or (when not 0) the back is this colour, shaded: a dark page's own colour would vanish */
 u32 rule, margin;          /* the back's ruled lines and margin line (alpha = strength); 0: a plain back */
 float rule_y0, rule_step;  /* the first rule and the pitch, in the sheet's frame */
 float margin_x;            /* the front's margin line (the back has it mirrored) */
 u32 shadow;                /* shadow colour (alpha ignored) */
 u32 ink;                   /* the back's ink (alpha = its strength) */
 const C2D_Image *art;      /* the back's whole-page ink drawing (302 x 191 for the Room's sheet), or NULL */
} page_curl_look;

/* The sheet in `pic` (a picture of the touch screen) curled at `open` over what is already on the screen. */
void page_curl_draw(C3D_Tex *pic, float open, const page_curl_look *look);
/* A screen picture's part (x0, y0)-(x1, y1) where it was, copied (nothing when !shown). */
void page_picture_still(C3D_Tex *pic, float x0, float y0, float x1, float y1, bool shown);
/* Only the page area above the button bar is drawn on while `on`: the bar never moves and nothing covers it. */
void page_clip(bool on);
/* One convex polygon (n <= PAGE_CURL_MAX): textured from `tex` at uv (or solid when tex is NULL), per-vertex colour,
 * in the given citro2d mode. */
void page_fan(C3D_Tex *tex, u32 mode, int n, const float pos[][2], const float uv[][2], const u32 *colour);
