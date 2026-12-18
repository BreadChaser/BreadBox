extern const char *mod_doodle_key_norm(const char *key, char out[DOODLE_KEY_MAX]);
extern void mod_doodle_seal(doodle_t *d);
extern void mod_doodle_init(doodle_t *d, const char *page);
extern bool mod_doodle_pen(doodle_t *d, int tool, float x, float y, bool first, doodle_seg *seg);
extern void mod_doodle_pen_up(doodle_t *d);
extern bool mod_doodle_undo(doodle_t *d);
extern void mod_doodle_clear(doodle_t *d);
extern bool mod_doodle_valid(const uint8_t *f, size_t size);
extern int mod_doodle_editor_step(doodle_editor *e, const doodle_keys *k, uint32_t down, uint32_t held, int x, int y, bool *first);
extern void mod_doodle_stamp(doodle_raster *r, const doodle_seg *s);
extern void mod_doodle_render(doodle_raster *r, const doodle_t *d);

static const bb_doodle_api doodle_api = {
 .key_norm = mod_doodle_key_norm,
 .seal = mod_doodle_seal,
 .init = mod_doodle_init,
 .pen = mod_doodle_pen,
 .pen_up = mod_doodle_pen_up,
 .undo = mod_doodle_undo,
 .clear = mod_doodle_clear,
 .valid = mod_doodle_valid,
 .editor_step = mod_doodle_editor_step,
 .stamp = mod_doodle_stamp,
 .render = mod_doodle_render,
};
