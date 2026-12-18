/* Typed sub-table for menu-only shelf box/title rules (modules/resident/shelf_frame.c). */
typedef struct {
 void (*title)(char *title, size_t cap, const char *const *types);
 float (*scale)(const float box_thw[3], const float clip_thw[3]);
 void (*rig)(float cam[6], const float pivot[3], float k);
 void (*cover)(float rect[4], float picture_w, float picture_h, float front_w, float front_h);
 int (*cells)(int boxes, float thinnest, float cubby, int most);
 int (*title_set)(const char *title, float mid, float y0, float len, float across, float most,
                  shelf_frame_measure measure, void *ctx, shelf_frame_set *out);
 int (*jewel_title_set)(const char *title, float mid, float y0, float len, float across, float most, float least,
                        float narrow, float track, shelf_frame_measure measure, void *ctx, shelf_frame_set *out);
 int (*jewel_steps_set)(const char *title, float mid, float y0, float len, int sizes,
                        shelf_frame_step_measure measure, void *ctx, shelf_frame_set *out);
} bb_shelf_frame_api;
