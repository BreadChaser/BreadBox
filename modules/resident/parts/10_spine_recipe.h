/* Synchronous CPU-only spine work. Buffers remain owned by the caller. */
typedef struct {
 bool (*parse)(const char *fields, bb_spine_recipe *out, bb_spine_scan scan);
 bool (*render)(const bb_spine_recipe *recipe, const uint32_t *cover, int width, int height,
                uint32_t panel[BB_SPINE_WIDTH * BB_SPINE_LENGTH]);
 uint32_t (*stock)(const char *title, uint32_t accent);
 bool (*oval)(const uint32_t *pixels, int stride, int height, float u, float v,
              float y, float w, float h, bb_spine_oval_layout *layout);
} bb_spine_recipe_api;
