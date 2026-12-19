typedef struct {
 void (*bind)(const bb_r15_ui_io *);
 bool (*rect_contains)(const r15_rect *r, float x, float y);
 void (*frame_active)(r15_frame_geo *out);
 void (*canvas_layout)(const r15_frame_geo *frame, r15_rect *canvas_out);
 uint32_t (*home_touch_dispatch)(int active_tab, bool has_continue,
                                 uint32_t secondary_key, float x, float y,
                                 int *tab_hit_out, bool *continue_hit_out);
 uint32_t (*continue_touch_dispatch)(bool has_selection, float x, float y,
                                     int *slot_pill_out, int *row_hit_out);
 uint32_t (*shelf_touch_dispatch)(bool has_game, bool is_favorite, bool can_sort,
                                  bool has_az, int active_letter, uint32_t populated_mask,
                                  int total_rows, int selected_row, float x, float y,
                                  int *az_letter_out, bool *card_hit_out, int *row_hit_out);
 uint32_t (*game_card_touch_dispatch)(bool is_favorite, float x, float y,
                                      int *slot_pill_out, int *row_hit_out);
 uint32_t (*pause_touch_dispatch)(bool can_load, bool rewind_available,
                                  bool fast_forward_active, bool has_cheats,
                                  float x, float y, int *rail_idx_out, int *row_hit_out);
 uint32_t (*settings_touch_dispatch)(const char *primary_label, bool can_clear,
                                     const char *clear_label, bool can_reset,
                                     float x, float y, int *row_hit_out);
 int (*doodle_touch_dispatch)(int active_tool, bool can_undo, bool has_ink,
                              bool notes_mode, float x, float y);
 void (*draw_home_screen)(const r15_home_page_view *view);
 void (*draw_continue_screen)(const char *title, const void *cont_img, int active_slot,
                              const bool occupied[R15_SLOT_PILL_COUNT],
                              const r15_row_view *rows, int row_count, int selected_row);
 void (*draw_shelf_screen)(const char *header_title, const char *eyebrow,
                           r15_art_source art_src, const void *art_img, int active_slot,
                           const char *game_title, const char *meta_line,
                           bool has_game, bool is_favorite, bool can_sort,
                           bool has_az, int active_letter, uint32_t populated_mask,
                           const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                           int row_count, int selected_row);
 void (*draw_game_card_screen)(const char *title, r15_art_source art_src, const void *art_img,
                               int active_slot, const bool occupied[R15_SLOT_PILL_COUNT],
                               bool is_favorite, const r15_row_view *rows, int row_count,
                               int selected_row);
 void (*draw_pause_screen)(const char *title, const char *notice_line,
                           bool can_load, bool rewind_available,
                           bool fast_forward_active, bool has_cheats,
                           r15_row_fn row_cb, void *ud, int row_count,
                           int scroll_row, int selected_row);
 void (*draw_settings_screen)(const char *title, const char *eyebrow,
                              const char *primary_label, bool can_clear,
                              const char *clear_label, bool can_reset,
                              const r15_row_view *rows, int row_count,
                              int scroll_row, int selected_row);
 void (*draw_doodle_screen)(int active_tool, bool can_undo, bool has_ink, bool notes_mode);
 void (*play_panel_draw)(const r15_play_panel *panel);
 void (*play_panel_geometry)(const r15_play_panel *panel, r15_play_panel_geo *out);
 uint32_t (*bar_card_touch_dispatch)(const r15_bar_button *bar, int nbar,
                                     bool has_notice, int nrows, int *sel,
                                     int max_visible, float x, float y);
 void (*draw_bar_card_screen)(const char *title, const char *eyebrow,
                              const char *notice,
                              const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                              int nrows, int scroll_row, int sel,
                              int max_visible,
                              const r15_bar_button *bar, int nbar);
 void (*draw_progress_screen)(const char *title, const char *message,
                              int percent, bool can_cancel);
 int (*confirm_popup_hit)(float x, float y);
 void (*draw_confirm_popup)(const char *title, const char *message,
                            const char *yes_label, const char *no_label,
                            int lit, bool has_bg);
 unsigned (*loading)(unsigned event, const char *title, unsigned now, unsigned at, unsigned ceiling, unsigned ms);
 void (*highlight_at)(const bb_theme_pack *, const r15_rect *, float);
} bb_r15_ui_api;
