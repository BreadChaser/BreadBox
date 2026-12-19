extern bool mod_spine_parse_fields(const char *fields, bb_spine_recipe *out, bb_spine_scan scan);
extern bool mod_spine_recipe_render(const bb_spine_recipe *recipe, const uint32_t *cover, int width, int height,
                                    uint32_t panel[BB_SPINE_WIDTH * BB_SPINE_LENGTH]);
extern uint32_t mod_spine_carton_stock(const char *title, uint32_t accent);
extern bool mod_spine_oval(const uint32_t *pixels, int stride, int height, float u, float v,
                          float y, float w, float h, bb_spine_oval_layout *layout);

static const bb_spine_recipe_api spine_recipe_api = {
 .parse = mod_spine_parse_fields,
 .render = mod_spine_recipe_render,
 .stock = mod_spine_carton_stock,
 .oval = mod_spine_oval,
};
