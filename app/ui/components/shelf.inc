static void draw_top(void *unused)
{
 (void)unused;
 if(entry_scene)entry_scene->draw_top(entry_scene->userdata);
 else shelf_draw_with_cover_status(&view);
 home_slow_banner();
 ui_notice_offline(covers_offline_frames());   // "no internet": once a session, a struck-out signal
 bb_update_draw_notice();
}

static void draw_bottom(void *unused)
{
 (void)unused; ui_begin();
 if (bb_loading_visible()) { bb_loading_bottom(NULL); return; }
 int nbar; const ui_button_t *buttons = bar(&nbar);
 (void)buttons;
 doodle_page_next();   /* the shown card or list carries the page's drawing (doodle.h) */
#ifdef __3DS__
 shelf_r15_draw_bottom(&view);
 doodle_layer(UI_CARD_Z_DOODLE_R15);   /* the page's drawing and the pencil, over the Round 15 screen (doodle.h) */
#else
 if(theme_is_room()){shelf_scene_bottom(&view);ui_bar_draw(buttons,nbar);}
 else list_look_library_bottom(&view,buttons,nbar);
#endif
 ui_trace_library(&view,buttons,nbar);
}
