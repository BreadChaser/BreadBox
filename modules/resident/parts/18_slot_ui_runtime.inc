extern void mod_slot_ui_bind(const bb_slot_ui_io *);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
extern const char *mod_slot_ui_failure(int result);
#endif
extern void mod_slot_ui_probe_cached(const char *system_id, const char *game_key,
                                     bool occupied_out[BB_SLOT_UI_COUNT]);
extern bb_slot_ui_result mod_slot_ui_open_game(const char *system_id, const char *game_path,
                                 const char *game_key, const char *game_title,
                                 int active_slot, bool start_on_import,
                                 int (*earlier_saves_fn)(const char *path),
                                 void (*draw_top)(void *ud));

static const bb_slot_ui_api slot_ui_api = {
 .bind = mod_slot_ui_bind,
 .probe_cached = mod_slot_ui_probe_cached,
 .open_game = mod_slot_ui_open_game,
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 .failure = mod_slot_ui_failure,
#endif
};
