/* Private resident-module draw/UI shim for r15_chrome.c and r15_screens.c.
 * Allows components/r15_chrome.inc and components/r15_screens.inc to compile
 * directly inside resident.bbm with zero 3DS SDK dependencies. */
#pragma once
#ifdef __arm__
#include "mod_libc.h"
#else
#include <math.h>
#endif
#include "theme_assets.h"
#include "theme_assets_io.h"
#include "r15_ui_io.h"
#include "ui_style.h"

typedef uint32_t u32;
typedef uint16_t u16;
typedef bb_theme_subtex Tex3DS_SubTexture;
typedef bb_theme_img C2D_Image;
typedef bb_r15_tint C2D_ImageTint;

#define C2D_AlignCenter BB_R15_ALIGN_CENTER
#define C2D_WithColor   BB_R15_WITH_COLOR

static inline void C2D_PlainImageTint(C2D_ImageTint *t, uint32_t color, float blend)
{
 t->color = color;
 t->blend = blend;
}

static inline uint32_t r15_mod_theme_alpha(uint32_t c, int a)
{
 return (c & 0x00ffffffu) | ((uint32_t)(a < 0 ? 0 : a > 255 ? 255 : a) << 24);
}
#define theme_alpha r15_mod_theme_alpha

extern const bb_r15_ui_io *mod_r15_io;
extern const bb_theme_pack *mod_theme_pack_builtin(bb_theme_base base);
extern const bb_theme_pack *mod_theme_pack_active(void);
extern int mod_theme_assets_icon_slot_by_name(const char *name);
extern bool mod_theme_assets_image(bb_theme_tex_slot slot, bb_theme_img *out);
extern bool mod_theme_assets_icon_image(int icon_slot, bb_theme_img *out);

#define theme_pack_builtin             mod_theme_pack_builtin
#define theme_pack_active              mod_theme_pack_active
#define theme_assets_icon_slot_by_name mod_theme_assets_icon_slot_by_name
#define theme_assets_image             mod_theme_assets_image
#define theme_assets_icon_image        mod_theme_assets_icon_image

#define C2D_DrawRectSolid(x, y, z, w, h, c) \
 do { if (mod_r15_io && mod_r15_io->draw_rect) mod_r15_io->draw_rect((x), (y), (z), (w), (h), (c)); } while (0)
#define C2D_DrawCircleSolid(x, y, z, r, c) \
 do { if (mod_r15_io && mod_r15_io->draw_circle) mod_r15_io->draw_circle((x), (y), (z), (r), (c)); } while (0)
#define C2D_DrawImageAt(img, x, y, z, tint, sx, sy) \
 do { if (mod_r15_io && mod_r15_io->draw_image) { const C2D_Image _r15_im = (img); mod_r15_io->draw_image(&_r15_im, (x), (y), (z), (tint), (sx), (sy)); } } while (0)
#define ui_text_ex(f, x, y, sz, c, fl, s) \
 do { if (mod_r15_io && mod_r15_io->text_ex) mod_r15_io->text_ex((f), (x), (y), (sz), (c), (fl), (s)); } while (0)
#define ui_text_width(f, sz, s) \
 ((mod_r15_io && mod_r15_io->text_width) ? mod_r15_io->text_width((f), (sz), (s)) : 0.0f)
#define ui_fit(s, sz, w) \
 ((mod_r15_io && mod_r15_io->fit) ? mod_r15_io->fit((s), (sz), (w)) : (s))
#define ui_fit_ex(f, s, sz, mn, w, os) \
 ((mod_r15_io && mod_r15_io->fit_ex) ? mod_r15_io->fit_ex((f), (s), (sz), (mn), (w), (os)) : (s))
#define ui_icon_draw(id, cx, cy, sz, fg, bg) \
 do { if (mod_r15_io && mod_r15_io->icon_draw) mod_r15_io->icon_draw((id), (cx), (cy), (sz), (fg), (bg)); } while (0)
#define libui_font() \
 ((mod_r15_io && mod_r15_io->title_font) ? mod_r15_io->title_font() : NULL)
const void *mod_r15_body_font(void);
#define r15_body_font() mod_r15_body_font()
#define r15_body_scale() \
 ((mod_r15_io && mod_r15_io->body_scale) ? mod_r15_io->body_scale() : 1.0f)
#define ui_face_baseline(face) \
 ((mod_r15_io && mod_r15_io->face_baseline) ? mod_r15_io->face_baseline(face) : 24.0f)
#define UI_ICON_DISC (mod_r15_icon_to_ui(R15_ACT_ICON_DISC))
#define UI_ICON_STAR (mod_r15_icon_to_ui(R15_ACT_ICON_STAR))

/* Symbol prefixes for resident module exports. */
#define r15_rect_contains              mod_r15_rect_contains
#define r15_frame_layout               mod_r15_frame_layout
#define r15_frame_active               mod_r15_frame_active
#define r15_rail_layout                mod_r15_rail_layout
#define r15_rail_hit                   mod_r15_rail_hit
#define r15_rule_y                     mod_r15_rule_y
#define r15_baseline_y                 mod_r15_baseline_y
#define r15_list_layout                mod_r15_list_layout
#define r15_list_hit                   mod_r15_list_hit
#define r15_scrollbar_rect             mod_r15_scrollbar_rect
#define r15_az_layout                  mod_r15_az_layout
#define r15_az_hit                     mod_r15_az_hit
#define r15_az_char                    mod_r15_az_char
#define r15_az_window_layout           mod_r15_az_window_layout
#define r15_az_window_hit              mod_r15_az_window_hit
#define r15_play_panel_layout          mod_r15_play_panel_layout
#define r15_button_style_pref          mod_r15_button_style_pref
#define r15_chrome_draw_surface        mod_r15_chrome_draw_surface
#define r15_chrome_draw_rail           mod_r15_chrome_draw_rail
#define r15_chrome_draw_highlight_at   mod_r15_chrome_draw_highlight_at
#define r15_chrome_draw_row_highlight  mod_r15_chrome_draw_row_highlight
#define r15_chrome_draw_key_badge      mod_r15_chrome_draw_key_badge
#define r15_chrome_draw_sketch_frame   mod_r15_chrome_draw_sketch_frame
#define r15_chrome_draw_scrollbar      mod_r15_chrome_draw_scrollbar
#define r15_chrome_draw_grid           mod_r15_chrome_draw_grid
#define r15_chrome_draw_az             mod_r15_chrome_draw_az
#define r15_chrome_draw_play_panel     mod_r15_chrome_draw_play_panel

#define r15_icon_to_ui                 mod_r15_icon_to_ui
#define r15_shelf_art_source           mod_r15_shelf_art_source
#define r15_home_tab_actions           mod_r15_home_tab_actions
#define r15_home_rail_actions          mod_r15_home_rail_actions
#define r15_home_layout                mod_r15_home_layout
#define r15_home_layout_active         mod_r15_home_layout_active
#define r15_home_continue_hit          mod_r15_home_continue_hit
#define r15_continue_rail_actions      mod_r15_continue_rail_actions
#define r15_continue_layout            mod_r15_continue_layout
#define r15_continue_layout_active     mod_r15_continue_layout_active
#define r15_slot_pills_hit             mod_r15_slot_pills_hit
#define r15_shelf_rail_actions         mod_r15_shelf_rail_actions
#define r15_shelf_layout               mod_r15_shelf_layout
#define r15_game_card_rail_actions     mod_r15_game_card_rail_actions
#define r15_game_card_layout           mod_r15_game_card_layout
#define r15_pause_rail_actions         mod_r15_pause_rail_actions
#define r15_pause_layout               mod_r15_pause_layout
#define r15_settings_rail_actions      mod_r15_settings_rail_actions
#define r15_settings_layout            mod_r15_settings_layout
#define r15_notes_rail_actions         mod_r15_notes_rail_actions
#define r15_doodle_rail_actions        mod_r15_doodle_rail_actions
#define r15_canvas_layout              mod_r15_canvas_layout
#define r15_slot_badge                 mod_r15_slot_badge
#define r15_header_eyebrow             mod_r15_header_eyebrow
#define r15_home_touch_dispatch        mod_r15_home_touch_dispatch
#define r15_continue_touch_dispatch    mod_r15_continue_touch_dispatch
#define r15_shelf_touch_dispatch       mod_r15_shelf_touch_dispatch
#define r15_game_card_touch_dispatch   mod_r15_game_card_touch_dispatch
#define r15_pause_touch_dispatch       mod_r15_pause_touch_dispatch
#define r15_settings_touch_dispatch    mod_r15_settings_touch_dispatch
#define r15_doodle_touch_dispatch      mod_r15_doodle_touch_dispatch
#define r15_draw_header                mod_r15_draw_header
#define r15_draw_header_bounded        mod_r15_draw_header_bounded
#define r15_draw_list_rows             mod_r15_draw_list_rows
#define r15_draw_slot_pills            mod_r15_draw_slot_pills
#define r15_draw_polaroid              mod_r15_draw_polaroid
#define r15_draw_home_screen           mod_r15_draw_home_screen
#define r15_draw_continue_screen       mod_r15_draw_continue_screen
#define r15_draw_shelf_screen          mod_r15_draw_shelf_screen
#define r15_draw_game_card_screen      mod_r15_draw_game_card_screen
#define r15_draw_pause_screen          mod_r15_draw_pause_screen
#define r15_draw_settings_screen       mod_r15_draw_settings_screen
#define r15_draw_doodle_screen         mod_r15_draw_doodle_screen
#define r15_play_panel_draw            mod_r15_play_panel_draw
#define r15_play_panel_geometry        mod_r15_play_panel_geometry
#define r15_bar_card_rail_actions      mod_r15_bar_card_rail_actions
#define r15_bar_card_layout            mod_r15_bar_card_layout
#define r15_bar_card_scroll            mod_r15_bar_card_scroll
#define r15_bar_card_touch_dispatch    mod_r15_bar_card_touch_dispatch
#define r15_draw_bar_card_screen       mod_r15_draw_bar_card_screen
#define r15_draw_progress_screen       mod_r15_draw_progress_screen
#define r15_confirm_popup_layout       mod_r15_confirm_popup_layout
#define r15_confirm_popup_hit          mod_r15_confirm_popup_hit
#define r15_draw_confirm_popup         mod_r15_draw_confirm_popup

/* Forward declarations for cross-file and forward-reference calls inside resident.bbm. */
extern bool mod_r15_rect_contains(const r15_rect *r, float x, float y);
extern void mod_r15_frame_layout(const bb_theme_pack *pack, int rail_side_override,
                                 int rail_labels_override, r15_frame_geo *out);
extern void mod_r15_frame_active(r15_frame_geo *out);
extern void mod_r15_rail_layout(const r15_frame_geo *frame, const r15_rail_action *actions,
                                int action_count, r15_rail_geo *out);
extern int mod_r15_rail_hit(const r15_rail_geo *geo, float x, float y);
extern int mod_r15_rule_y(const bb_theme_pack *pack, int line_index);
extern int mod_r15_baseline_y(const bb_theme_pack *pack, int line_index);
extern void mod_r15_list_layout(const bb_theme_pack *pack, const r15_rect *content,
                                int header_lines, bool has_az_strip, r15_list_geo *out);
extern int mod_r15_list_hit(const r15_list_geo *geo, float x, float y);
extern bool mod_r15_scrollbar_rect(const r15_list_geo *geo, int total_rows, int scroll_row, r15_rect *out);
extern void mod_r15_az_layout(const r15_rect *content, r15_az_geo *out);
extern int mod_r15_az_hit(const r15_az_geo *geo, float x, float y);
extern char mod_r15_az_char(int index);
extern void mod_r15_play_panel_layout(const r15_play_panel *panel, r15_play_panel_geo *out);
extern int mod_r15_icon_to_ui(int icon);
extern int mod_r15_button_style_pref(void);
extern void mod_r15_chrome_draw_surface(const bb_theme_pack *pack, const r15_frame_geo *frame);
extern void mod_r15_chrome_draw_rail(const bb_theme_pack *pack, const r15_frame_geo *frame,
                                     const r15_rail_geo *rail, const r15_rail_action *actions, int action_count);
extern void mod_r15_chrome_draw_row_highlight(const bb_theme_pack *pack, const r15_rect *band);
extern void mod_r15_chrome_draw_key_badge(const bb_theme_pack *pack, float cx, float cy,
                                          float w, float h, float font_size, const char *label, float z);
extern void mod_r15_chrome_draw_sketch_frame(const bb_theme_pack *pack, const r15_rect *r, float z, uint32_t color);
extern void mod_r15_chrome_draw_grid(const bb_theme_pack *pack, const r15_frame_geo *frame, const r15_rect *clip);
extern void mod_r15_chrome_draw_scrollbar(const bb_theme_pack *pack, const r15_list_geo *list, int total_rows, int scroll_row);
extern void mod_r15_chrome_draw_az(const bb_theme_pack *pack, const r15_az_geo *az, int active_letter, uint32_t populated_mask);
extern void mod_r15_chrome_draw_play_panel(const bb_theme_pack *pack, const r15_play_panel *panel);
