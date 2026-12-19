extern void mod_r15_bind(const bb_r15_ui_io *);
extern bool mod_r15_rect_contains(const r15_rect *r, float x, float y);
extern void mod_r15_frame_active(r15_frame_geo *out);
extern void mod_r15_canvas_layout(const r15_frame_geo *frame, r15_rect *canvas_out);
extern uint32_t mod_r15_home_touch_dispatch(int active_tab, bool has_continue,
                                            uint32_t secondary_key, float x, float y,
                                            int *tab_hit_out, bool *continue_hit_out);
extern uint32_t mod_r15_continue_touch_dispatch(bool has_selection, float x, float y,
                                                int *slot_pill_out, int *row_hit_out);
extern uint32_t mod_r15_shelf_touch_dispatch(bool has_game, bool is_favorite, bool can_sort,
                                             bool has_az, int active_letter, uint32_t populated_mask,
                                             int total_rows, int selected_row, float x, float y,
                                             int *az_letter_out, bool *card_hit_out, int *row_hit_out);
extern uint32_t mod_r15_game_card_touch_dispatch(bool is_favorite, float x, float y,
                                                 int *slot_pill_out, int *row_hit_out);
extern uint32_t mod_r15_pause_touch_dispatch(bool can_load, bool rewind_available,
                                             bool fast_forward_active, bool has_cheats,
                                             float x, float y, int *rail_idx_out, int *row_hit_out);
extern uint32_t mod_r15_settings_touch_dispatch(const char *primary_label, bool can_clear,
                                                const char *clear_label, bool can_reset,
                                                float x, float y, int *row_hit_out);
extern int mod_r15_doodle_touch_dispatch(int active_tool, bool can_undo, bool has_ink,
                                         bool notes_mode, float x, float y);
extern void mod_r15_draw_home_screen(const r15_home_page_view *view);
extern void mod_r15_draw_continue_screen(const char *title, const void *cont_img, int active_slot,
                                         const bool occupied[R15_SLOT_PILL_COUNT],
                                         const r15_row_view *rows, int row_count, int selected_row);
extern void mod_r15_draw_shelf_screen(const char *header_title, const char *eyebrow,
                                      r15_art_source art_src, const void *art_img, int active_slot,
                                      const char *game_title, const char *meta_line,
                                      bool has_game, bool is_favorite, bool can_sort,
                                      bool has_az, int active_letter, uint32_t populated_mask,
                                      const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                                      int row_count, int selected_row);
extern void mod_r15_draw_game_card_screen(const char *title, r15_art_source art_src, const void *art_img,
                                          int active_slot, const bool occupied[R15_SLOT_PILL_COUNT],
                                          bool is_favorite, const r15_row_view *rows, int row_count,
                                          int selected_row);
extern void mod_r15_draw_pause_screen(const char *title, const char *notice_line,
                                      bool can_load, bool rewind_available,
                                      bool fast_forward_active, bool has_cheats,
                                      r15_row_fn row_cb, void *ud, int row_count,
                                      int scroll_row, int selected_row);
extern void mod_r15_draw_settings_screen(const char *title, const char *eyebrow,
                                         const char *primary_label, bool can_clear,
                                         const char *clear_label, bool can_reset,
                                         const r15_row_view *rows, int row_count,
                                         int scroll_row, int selected_row);
extern void mod_r15_draw_doodle_screen(int active_tool, bool can_undo, bool has_ink, bool notes_mode);
extern void mod_r15_play_panel_draw(const r15_play_panel *panel);
extern void mod_r15_play_panel_geometry(const r15_play_panel *panel, r15_play_panel_geo *out);
extern uint32_t mod_r15_bar_card_touch_dispatch(const r15_bar_button *bar, int nbar,
                                                bool has_notice, int nrows, int *sel,
                                                int max_visible, float x, float y);
extern void mod_r15_draw_bar_card_screen(const char *title, const char *eyebrow,
                                         const char *notice,
                                         const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                                         int nrows, int scroll_row, int sel,
                                         int max_visible,
                                         const r15_bar_button *bar, int nbar);
extern unsigned mod_r15_loading(unsigned event, const char *title, unsigned now, unsigned at, unsigned ceiling, unsigned ms);
extern void mod_r15_draw_progress_screen(const char *title, const char *message,
                                         int percent, bool can_cancel);
extern int mod_r15_confirm_popup_hit(float x, float y);
extern void mod_r15_draw_confirm_popup(const char *title, const char *message,
                                       const char *yes_label, const char *no_label,
                                       int lit, bool has_bg);

extern void mod_r15_chrome_draw_highlight_at(const bb_theme_pack *pack, const r15_rect *band, float z);
static const bb_r15_ui_api r15_ui_api = {
 .highlight_at = mod_r15_chrome_draw_highlight_at,
 .bind = mod_r15_bind,
 .rect_contains = mod_r15_rect_contains,
 .frame_active = mod_r15_frame_active,
 .canvas_layout = mod_r15_canvas_layout,
 .home_touch_dispatch = mod_r15_home_touch_dispatch,
 .continue_touch_dispatch = mod_r15_continue_touch_dispatch,
 .shelf_touch_dispatch = mod_r15_shelf_touch_dispatch,
 .game_card_touch_dispatch = mod_r15_game_card_touch_dispatch,
 .pause_touch_dispatch = mod_r15_pause_touch_dispatch,
 .settings_touch_dispatch = mod_r15_settings_touch_dispatch,
 .doodle_touch_dispatch = mod_r15_doodle_touch_dispatch,
 .draw_home_screen = mod_r15_draw_home_screen,
 .draw_continue_screen = mod_r15_draw_continue_screen,
 .draw_shelf_screen = mod_r15_draw_shelf_screen,
 .draw_game_card_screen = mod_r15_draw_game_card_screen,
 .draw_pause_screen = mod_r15_draw_pause_screen,
 .draw_settings_screen = mod_r15_draw_settings_screen,
 .draw_doodle_screen = mod_r15_draw_doodle_screen,
 .play_panel_draw = mod_r15_play_panel_draw,
 .play_panel_geometry = mod_r15_play_panel_geometry,
 .bar_card_touch_dispatch = mod_r15_bar_card_touch_dispatch,
 .draw_bar_card_screen = mod_r15_draw_bar_card_screen,
 .loading = mod_r15_loading,
 .draw_progress_screen = mod_r15_draw_progress_screen,
 .confirm_popup_hit = mod_r15_confirm_popup_hit,
 .draw_confirm_popup = mod_r15_draw_confirm_popup,
};
