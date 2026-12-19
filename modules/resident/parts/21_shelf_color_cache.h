typedef struct {
 void (*bind)(const bb_shelf_color_cache_io *);
 bool (*box_color_entry)(const bb_shelf_box_info *box, bb_shelf_box_color *out);
 bool (*capture)(const void *boxes, int n);
 void (*seat)(void);
 bool (*take)(bb_shelf_box_color **out, int *count);
 bb_shelf_box_color *(*read)(int *count);
 bool (*queue)(const bb_shelf_box_color *colors, int count, bool settled);
} bb_shelf_color_cache_api;
