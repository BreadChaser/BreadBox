typedef struct {
 void (*bind)(const bb_theme_assets_io *);
 const char *(*model_name)(int cfg_model);
 bool (*sync_active)(void);
 void (*notify_theme_change)(void);
 void (*release_top)(void);
 void (*restore_top)(void);
 bool (*load_preview)(const bb_theme_pack *pack);
 void (*release_preview)(void);
 void (*shutdown)(void);
 bool (*image)(bb_theme_tex_slot slot, bb_theme_img *out);
 void *(*body_font)(void);
 uint32_t (*font_gen)(void);
} bb_theme_assets_api;
