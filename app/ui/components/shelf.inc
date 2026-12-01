// Shared shelf presentation: the room and the desk are artwork (shelf_scene.c);
// the touch tabs are the shared style-7 bar in the room theme's colours.
static void draw_top(void *unused)
{
 (void)unused;
 if(entry_scene)entry_scene->draw_top(entry_scene->userdata);
 else if(theme_is_room())shelf_scene_top(&view);else list_look_library_top(&view);
 home_slow_banner();
 ui_notice_offline(covers_offline_frames());   // "no internet": once a session, a struck-out signal
 bb_update_draw_notice();
}

static void draw_bottom(void *unused)
{
 (void)unused;
 ui_begin();
 int nbar;
 const ui_button_t *buttons = bar(&nbar);
 doodle_page_next();   /* the shown card or list carries the page's drawing (doodle.h) */
 if(theme_is_room()){shelf_scene_bottom(&view);ui_bar_draw(buttons,nbar);}
 else list_look_library_bottom(&view,buttons,nbar);
 ui_trace_library(&view,buttons,nbar);
}
