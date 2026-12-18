extern void mod_theme_assets_bind(const bb_theme_assets_io *);
extern const char *mod_theme_assets_model_name(int cfg_model);
extern bool mod_theme_assets_sync_active(void);
extern void mod_theme_assets_notify_theme_change(void);
extern void mod_theme_assets_release_top(void);
extern void mod_theme_assets_restore_top(void);
extern bool mod_theme_assets_load_preview(const bb_theme_pack *pack);
extern void mod_theme_assets_release_preview(void);
extern void mod_theme_assets_shutdown(void);
extern bool mod_theme_assets_image(bb_theme_tex_slot slot, bb_theme_img *out);
extern void *mod_theme_assets_body_font(void);
extern uint32_t mod_theme_assets_font_gen(void);

static const bb_theme_assets_api theme_assets_api = {
 .bind = mod_theme_assets_bind,
 .model_name = mod_theme_assets_model_name,
 .sync_active = mod_theme_assets_sync_active,
 .notify_theme_change = mod_theme_assets_notify_theme_change,
 .release_top = mod_theme_assets_release_top,
 .restore_top = mod_theme_assets_restore_top,
 .load_preview = mod_theme_assets_load_preview,
 .release_preview = mod_theme_assets_release_preview,
 .shutdown = mod_theme_assets_shutdown,
 .image = mod_theme_assets_image,
 .body_font = mod_theme_assets_body_font,
 .font_gen = mod_theme_assets_font_gen,
};
