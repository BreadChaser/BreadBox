/* Typed sub-table for menu-only notebook doodle stroke/raster/editor/CRC engine (modules/resident/doodle_engine.c). */
typedef struct {
 const char *(*key_norm)(const char *key, char out[DOODLE_KEY_MAX]);
 void (*seal)(doodle_t *d);
 void (*init)(doodle_t *d, const char *page);
 bool (*pen)(doodle_t *d, int tool, float x, float y, bool first, doodle_seg *seg);
 void (*pen_up)(doodle_t *d);
 bool (*undo)(doodle_t *d);
 void (*clear)(doodle_t *d);
 bool (*valid)(const uint8_t *f, size_t size);
 int (*editor_step)(doodle_editor *e, const doodle_keys *k, uint32_t down, uint32_t held, int x, int y, bool *first);
 void (*stamp)(doodle_raster *r, const doodle_seg *s);
 void (*render)(doodle_raster *r, const doodle_t *d);
} bb_doodle_api;
