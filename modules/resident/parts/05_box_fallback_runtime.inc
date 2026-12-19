/* The cover lane owns these allocations and releases the returned strip with app free(). */
void *mod_box_alloc(size_t bytes) { return g_imp.alloc(bytes); }
void mod_box_free(void *ptr) { g_imp.dealloc(ptr); }

extern box_front_strap *mod_box_front_strap_extract(box_front_style style, const uint32_t *pixels, int w, int h);
extern bool mod_box_front_paint_strap(box_front_style style, const char *title, const unsigned char *font,
                                     unsigned font_bytes, uint32_t *pixels, const box_front_strap *strap);
