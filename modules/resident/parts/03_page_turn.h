/* Portable description of the curling sheet passed into modules/resident/page_curl_draw.c. */
typedef struct {
 float x0, y0, w, h, tilt;
 float radius;
 uint32_t back;
 uint32_t back_solid;
 uint32_t rule, margin;
 float rule_y0, rule_step;
 float margin_x;
 uint32_t shadow;
 uint32_t ink;
 void *art_tex;
 float art_left, art_top, art_right, art_bottom;
 uint32_t mode_solid, mode_image, mode_text;
} bb_page_curl_desc;

typedef struct {
 void (*fan)(void *tex, uint32_t mode, int n, const float pos[][2], const float uv[][2], const uint32_t *colour);
 void (*opaque)(bool on);
} bb_page_curl_sink;

/* Typed sub-table for menu-only notebook page-turn geometry/timing/draw (modules/resident/page_turn_model.c + page_curl_draw.c). */
typedef struct {
 float (*turn_open)(const page_turn_state *s);
 bool (*turn_frame)(page_turn_state *s, float dt);
 void (*curl_setup)(page_curl *g, float w, float h, float radius, float angle);
 bool (*curl_map)(const page_curl *g, float line, float x, float y, float out[2], float *bend);
 int (*curl_clip)(const float in[][2], int n, float nx, float ny, float c, float out[PAGE_CURL_MAX][2]);
 int (*curl_band)(const page_curl *g, float w, float h, float a, float b, float poly[PAGE_CURL_MAX][2]);
 float (*curl_shade)(float bend);
 float (*curl_shadow)(float open);
 int (*back_pick)(uint32_t *seed, int lights, int collages, int last);
 void (*curl_draw)(void *pic, float open, const bb_page_curl_desc *look, const bb_page_curl_sink *sink);
} bb_page_turn_api;
