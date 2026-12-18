extern void mod_theme_pack_bind(const bb_theme_pack_io *);
extern const char *mod_theme_pack_room_style_id(const bb_theme_pack *pack);
extern bool mod_theme_pack_room_path(const bb_theme_pack *pack, char *out, size_t cap);
extern bool mod_theme_pack_poster_path(const bb_theme_pack *pack, char *out, size_t cap);
extern bool mod_theme_pack_props_path(const bb_theme_pack *pack, char *out, size_t cap);
extern bool mod_theme_pack_font_path(const bb_theme_pack *pack, char *out, size_t cap);
extern int mod_theme_pack_load_builtins(void);
extern int mod_theme_pack_scan_sd(void);
extern int mod_theme_pack_scan_extras(const char *fonts_dir, const char *icons_dir);
extern int mod_theme_pack_sd_font_count(void);
extern const char *mod_theme_pack_sd_font_name(int i);
extern int mod_theme_pack_sd_icons_count(void);
extern const char *mod_theme_pack_sd_icons_name(int i);
extern bool mod_theme_pack_sd_font_path(const char *name, char *out, size_t cap);
extern bool mod_theme_pack_sd_icon_path(const char *pack, const char *icon_name, char *out, size_t cap);
extern void mod_theme_pack_registry_clear(void);
extern int mod_theme_pack_sd_count(void);
extern uint32_t mod_theme_pack_sd_generation(void);
extern const bb_theme_pack *mod_theme_pack_sd_get(int sd_index);
extern int mod_theme_pack_sd_find(const char *saved_or_raw_id);
extern const bb_theme_pack *mod_theme_pack_get(int index);
extern const bb_theme_pack *mod_theme_pack_active(void);

static const bb_theme_pack_api theme_pack_api = {
 .bind = mod_theme_pack_bind,
 .room_style_id = mod_theme_pack_room_style_id,
 .room_path = mod_theme_pack_room_path,
 .poster_path = mod_theme_pack_poster_path,
 .props_path = mod_theme_pack_props_path,
 .font_path = mod_theme_pack_font_path,
 .load_builtins = mod_theme_pack_load_builtins,
 .scan_sd = mod_theme_pack_scan_sd,
 .scan_extras = mod_theme_pack_scan_extras,
 .sd_font_count = mod_theme_pack_sd_font_count,
 .sd_font_name = mod_theme_pack_sd_font_name,
 .sd_icons_count = mod_theme_pack_sd_icons_count,
 .sd_icons_name = mod_theme_pack_sd_icons_name,
 .sd_font_path = mod_theme_pack_sd_font_path,
 .sd_icon_path = mod_theme_pack_sd_icon_path,
 .registry_clear = mod_theme_pack_registry_clear,
 .sd_count = mod_theme_pack_sd_count,
 .sd_generation = mod_theme_pack_sd_generation,
 .sd_get = mod_theme_pack_sd_get,
 .sd_find = mod_theme_pack_sd_find,
 .get = mod_theme_pack_get,
 .active = mod_theme_pack_active,
};
