extern void mod_shelf_color_cache_bind(const bb_shelf_color_cache_io *);
extern bool mod_shelf_box_color_entry(const bb_shelf_box_info *box, bb_shelf_box_color *out);
extern bool mod_shelf_color_cache_capture(const void *boxes, int n);
extern void mod_shelf_kept_colors_seat(void);
extern bool mod_shelf_color_cache_take(bb_shelf_box_color **out, int *count);
extern bb_shelf_box_color *mod_shelf_color_cache_read(int *count);
extern bool mod_shelf_color_cache_queue(const bb_shelf_box_color *colors, int count, bool settled);

static const bb_shelf_color_cache_api shelf_color_cache_api = {
 .bind = mod_shelf_color_cache_bind,
 .box_color_entry = mod_shelf_box_color_entry,
 .capture = mod_shelf_color_cache_capture,
 .seat = mod_shelf_kept_colors_seat,
 .take = mod_shelf_color_cache_take,
 .read = mod_shelf_color_cache_read,
 .queue = mod_shelf_color_cache_queue,
};
