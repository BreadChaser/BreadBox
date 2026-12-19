extern float mod_page_turn_open(const page_turn_state *s);
extern bool mod_page_turn_frame(page_turn_state *s, float dt);
extern void mod_page_curl_setup(page_curl *g, float w, float h, float radius, float angle);
extern bool mod_page_curl_map(const page_curl *g, float line, float x, float y, float out[2], float *bend);
extern int mod_page_curl_clip(const float in[][2], int n, float nx, float ny, float c, float out[PAGE_CURL_MAX][2]);
extern int mod_page_curl_band(const page_curl *g, float w, float h, float a, float b, float poly[PAGE_CURL_MAX][2]);
extern float mod_page_curl_shade(float bend);
extern float mod_page_curl_shadow(float open);
extern int mod_page_back_pick(uint32_t *seed, int lights, int collages, int last);
extern void mod_page_curl_draw(void *pic, float open, const bb_page_curl_desc *look, const bb_page_curl_sink *sink);

static const bb_page_turn_api page_turn_api = {
 .turn_open = mod_page_turn_open,
 .turn_frame = mod_page_turn_frame,
 .curl_setup = mod_page_curl_setup,
 .curl_map = mod_page_curl_map,
 .curl_clip = mod_page_curl_clip,
 .curl_band = mod_page_curl_band,
 .curl_shade = mod_page_curl_shade,
 .curl_shadow = mod_page_curl_shadow,
 .back_pick = mod_page_back_pick,
 .curl_draw = mod_page_curl_draw,
};
