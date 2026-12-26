/* What the shelf scene calls outside itself, as nothing (tests/shelf_scene_live). No headers on purpose: each
 * stand-in only returns 0 / NULL / false in the integer register. The ones that return a float, or must say yes
 * for a scene to be made, are written with their real types in check.c. */
#define NOTHING(name) long name() { return 0; }
/* Citro2D / Citro3D: no GPU, nothing drawn */
NOTHING(C2D_DrawCircleSolid) NOTHING(C2D_DrawText) NOTHING(C2D_DrawTriangle) NOTHING(C2D_SceneBegin) NOTHING(C2D_TextBufClear)
NOTHING(C2D_TextBufDelete) NOTHING(C2D_TextFontParse) NOTHING(C2D_TextGetDimensions) NOTHING(C2D_TextOptimize) NOTHING(C3D_DepthTest)
NOTHING(C3D_AlphaTest) NOTHING(C3D_AlphaBlend) NOTHING(C2D_Init) NOTHING(C2D_Fini) NOTHING(C2D_Prepare)
NOTHING(C3D_RenderTargetDelete) NOTHING(C3D_TexSetFilter) NOTHING(C3D_TexSetWrap)
/* covers: nothing arrived, nothing on the card */
NOTHING(covers_arriving) NOTHING(covers_cached_art_ready) NOTHING(covers_full) NOTHING(covers_get) NOTHING(covers_logo)
NOTHING(covers_logo_due) NOTHING(covers_preload) NOTHING(covers_shelf_preload_reach) NOTHING(covers_pump) NOTHING(covers_release_name) NOTHING(covers_return_offered)
NOTHING(covers_return_waits) NOTHING(covers_small) NOTHING(covers_small_known) NOTHING(covers_small_settled) NOTHING(covers_spine_due)
NOTHING(covers_spine_get) NOTHING(covers_spine_offer) NOTHING(covers_spine_on_card) NOTHING(covers_folder_for) NOTHING(covers_spine_clear)
NOTHING(covers_spine_held)
NOTHING(bb_index_generation) NOTHING(video_gpu_idle) NOTHING(bb_shelf_back_poll) NOTHING(C3D_TexFlush)
NOTHING(cover_game) NOTHING(spine_logo_bytes) NOTHING(spine_logo_identity) NOTHING(spine_logo_known_absent)
/* the room's GPU side and the hands: nothing drawn, no clip */
NOTHING(room_hands_camera) NOTHING(room_hands_draw) NOTHING(room_hands_light) NOTHING(room_hands_open) NOTHING(room_hands_use_track)
NOTHING(room_pace_add) NOTHING(room_scene_draw_library) NOTHING(room_scene_hands_light) NOTHING(room_scene_overlay_begin)
NOTHING(room_scene_overlay_end) NOTHING(room_hands_file)
/* cards, text and the rest of the menu */
NOTHING(bb_library_item) NOTHING(bb_library_key) NOTHING(look_rule) NOTHING(look_select) NOTHING(shelf_card_details)
NOTHING(shelf_card_letters) NOTHING(shelf_card_sketch) NOTHING(shelf_card_title_draw) NOTHING(shelf_scene_grain_start)
NOTHING(shelf_scene_grain_step) NOTHING(spine_edge_stock) NOTHING(spine_finish) NOTHING(spine_finish_close)
NOTHING(spine_finish_open) NOTHING(spine_paper) NOTHING(ui_card_draw) NOTHING(ui_card_header) NOTHING(ui_card_update)
NOTHING(ui_fit_lines) NOTHING(ui_icon_draw) NOTHING(ui_mark_row) NOTHING(ui_room_card_art) NOTHING(ui_room_card_text) NOTHING(ui_trace_target)
NOTHING(video_gpu_frame_begin) NOTHING(video_gpu_wait_previous) NOTHING(video_hold) NOTHING(svcStoreProcessDataCache) NOTHING(svcSleepThread)
NOTHING(LightEvent_Signal) NOTHING(LightLock_Lock) NOTHING(LightLock_Unlock) NOTHING(osGetTime) NOTHING(safe_begin) NOTHING(safe_finish)
NOTHING(safe_text_open) NOTHING(log_printf)
NOTHING(bb_settings_game)
