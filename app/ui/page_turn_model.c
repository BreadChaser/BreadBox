/* The page curl's timing and shape: no GPU, no clock (host test tests/page_turn). page_turn.c draws it.
 * Heavy geometry/timing routines live in modules/resident/page_turn_model.c on 3DS and are included
 * directly on host; tiny 1-line helpers stay resident. */
#include "page_turn.h"
#include <string.h>
#include "cold_code.h"
#include "ui_style.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"

static inline const bb_page_turn_api *pt_api(void)
{
 const bb_resident_exports *e = bb_resident_exports_get();
 return e ? e->page_turn : NULL;
}

BB_MENU_CODE float page_turn_open(const page_turn_state *s)
{
 const bb_page_turn_api *a = pt_api();
 return a ? a->turn_open(s) : 1.0f;
}

BB_MENU_CODE bool page_turn_frame(page_turn_state *s, float dt)
{
 const bb_page_turn_api *a = pt_api();
 return a ? a->turn_frame(s, dt) : false;
}

BB_MENU_CODE void page_curl_setup(page_curl *g, float w, float h, float radius, float angle)
{
 const bb_page_turn_api *a = pt_api();
 if (a) a->curl_setup(g, w, h, radius, angle);
}

BB_MENU_CODE bool page_curl_map(const page_curl *g, float line, float x, float y, float out[2], float *bend)
{
 const bb_page_turn_api *a = pt_api();
 return a ? a->curl_map(g, line, x, y, out, bend) : false;
}

BB_MENU_CODE int page_curl_clip(const float in[][2], int n, float nx, float ny, float c, float out[PAGE_CURL_MAX][2])
{
 const bb_page_turn_api *a = pt_api();
 return a ? a->curl_clip(in, n, nx, ny, c, out) : 0;
}

BB_MENU_CODE int page_curl_band(const page_curl *g, float w, float h, float a_v, float b_v, float poly[PAGE_CURL_MAX][2])
{
 const bb_page_turn_api *a = pt_api();
 return a ? a->curl_band(g, w, h, a_v, b_v, poly) : 0;
}

BB_MENU_CODE float page_curl_shade(float bend)
{
 const bb_page_turn_api *a = pt_api();
 return a ? a->curl_shade(bend) : 1.0f;
}

BB_MENU_CODE float page_curl_shadow(float open)
{
 const bb_page_turn_api *a = pt_api();
 return a ? a->curl_shadow(open) : 0.0f;
}

BB_MENU_CODE int page_back_pick(uint32_t *seed, int lights, int collages, int last)
{
 const bb_page_turn_api *a = pt_api();
 return a ? a->back_pick(seed, lights, collages, last) : 0;
}
#else
#include "../../modules/resident/page_turn_model.c"
#endif

#define PI_F 3.14159265f
static inline float pt_clamp01_res(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }

BB_MENU_CODE float page_turn_duration(int dir) { return dir < 0 ? UI_PAGE_TURN_BACK_S : UI_PAGE_TURN_S; }

BB_MENU_CODE bool page_turn_start(page_turn_state *s, int dir)
{
 bool clean = s->dir && s->shown;
 *s = (page_turn_state){ .armed = true, .armed_dir = dir };
 return clean;
}

BB_MENU_CODE bool page_turn_busy(const page_turn_state *s) { return s->armed || s->dir; }

BB_MENU_CODE float page_curl_angle(float open)
{
 return UI_PAGE_CURL_ANGLE_START + (UI_PAGE_CURL_ANGLE_END - UI_PAGE_CURL_ANGLE_START) * pt_clamp01_res(open);
}

BB_MENU_CODE float page_curl_line(const page_curl *g, float open) { return pt_clamp01_res(open) * (g->len + PI_F * g->r + 1); }

BB_MENU_CODE float page_curl_along(const page_curl *g, float x, float y) { return (x - g->cx) * g->dx + (y - g->cy) * g->dy; }

BB_MENU_CODE bool page_turn_animates(float scale) { return scale > 0; }
BB_MENU_CODE int page_turn_style_for(int forced, float scale)
{
 if (!page_turn_animates(scale)) return PAGE_TURN_OFF;
 if (forced > 0 && forced <= PAGE_TURN_STYLES) return forced - 1;
 return PAGE_TURN_CURL;
}
BB_MENU_CODE float page_turn_scaled_dt(float dt, float scale) { return scale > 0 ? dt / scale : dt; }

BB_MENU_CODE int page_turn_style_parse(const char *word)
{
 static const char names[PAGE_TURN_STYLES][5] BB_MENU_TEXT_CONST = { "off", "curl" };
 for (int i = 0; i < PAGE_TURN_STYLES; i++)
  if (!strcmp(word, names[i])) return i;
 return -1;
}

bool page_back_memory_ok(uint32_t heap_largest, uint32_t linear_free)
{
 return heap_largest >= UI_PAGE_TURN_HEAP_KEEP && linear_free >= UI_PAGE_BACK_FLOOR;
}
