#ifdef __arm__
extern void mod_cover_worker_bind(const struct bb_cover_worker_io *);
extern void mod_cover_lane_close(cover_lane *lane);
extern void mod_cover_lane_free(cover_lane *lane);
extern void mod_cover_state_flush(void);
extern enum spine_logo_answer mod_cover_spine_download(cover_lane *lane, const cover_record *record, spine_logo_pixels *out);
extern uint32_t * mod_cover_recipe_download(cover_lane *lane, const cover_record *record, int *w, int *h);
extern void mod_covers_worker_main(void *arg);
extern bool mod_covers_forwarder_icon(int, uint16_t *, bb_forwarder_icon_convert);
#else
static void mod_cover_worker_bind(const struct bb_cover_worker_io *io) { (void)io; }
static void mod_cover_lane_close(cover_lane *lane) { (void)lane; }
static void mod_cover_lane_free(cover_lane *lane) { (void)lane; }
static void mod_cover_state_flush(void) { }
static enum spine_logo_answer mod_cover_spine_download(cover_lane *lane, const cover_record *record, spine_logo_pixels *out) { (void)lane; (void)record; (void)out; return SPINE_LOGO_STOP; }
static uint32_t * mod_cover_recipe_download(cover_lane *lane, const cover_record *record, int *w, int *h) { (void)lane; (void)record; (void)w; (void)h; return NULL; }
static void mod_covers_worker_main(void *arg) { (void)arg; }
static bool mod_covers_forwarder_icon(int id, uint16_t *out, bb_forwarder_icon_convert convert)
{ (void)id; (void)out; (void)convert; return false; }
#endif
static const bb_cover_worker_api cover_worker_api = {
 .bind = mod_cover_worker_bind,
 .close_lane = mod_cover_lane_close,
 .free_lane = mod_cover_lane_free,
 .flush = mod_cover_state_flush,
 .spine = mod_cover_spine_download,
 .recipe = mod_cover_recipe_download,
 .run = mod_covers_worker_main,
 .icon = mod_covers_forwarder_icon,
};
