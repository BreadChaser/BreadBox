extern void mod_shelf_frame_title(char *title, size_t cap, const char *const *types);
extern float mod_shelf_frame_scale(const float box_thw[3], const float clip_thw[3]);
extern void mod_shelf_frame_rig(float cam[6], const float pivot[3], float k);
extern void mod_shelf_frame_cover(float rect[4], float picture_w, float picture_h, float front_w, float front_h);
extern int mod_shelf_frame_cells(int boxes, float thinnest, float cubby, int most);
extern int mod_shelf_frame_title_set(const char *title, float mid, float y0, float len, float across, float most,
                                     shelf_frame_measure measure, void *ctx, shelf_frame_set *out);
extern int mod_shelf_frame_jewel_title_set(const char *title, float mid, float y0, float len, float across, float most,
                                           float least, float narrow, float track, shelf_frame_measure measure,
                                           void *ctx, shelf_frame_set *out);
extern int mod_shelf_frame_jewel_steps_set(const char *title, float mid, float y0, float len, int sizes,
                                           shelf_frame_step_measure measure, void *ctx, shelf_frame_set *out);

static const bb_shelf_frame_api shelf_frame_api = {
 .title = mod_shelf_frame_title,
 .scale = mod_shelf_frame_scale,
 .rig = mod_shelf_frame_rig,
 .cover = mod_shelf_frame_cover,
 .cells = mod_shelf_frame_cells,
 .title_set = mod_shelf_frame_title_set,
 .jewel_title_set = mod_shelf_frame_jewel_title_set,
 .jewel_steps_set = mod_shelf_frame_jewel_steps_set,
};
