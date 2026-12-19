typedef struct {
 void (*bind)(const bb_slot_ui_io *);
 void (*probe_cached)(const char *system_id, const char *game_key,
                      bool occupied_out[BB_SLOT_UI_COUNT]);
 bb_slot_ui_result (*open_game)(const char *system_id, const char *game_path,
                  const char *game_key, const char *game_title,
                  int active_slot, bool start_on_import,
                  int (*earlier_saves_fn)(const char *path),
                  void (*draw_top)(void *ud));
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 const char *(*failure)(int result);   /* why a slot action did not happen (the screen's own words) */
#endif
} bb_slot_ui_api;
