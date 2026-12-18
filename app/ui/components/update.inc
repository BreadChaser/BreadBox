/* Shared update preference card; Round 15 bar-card on 3DS, ruled card on host tests. */
#ifdef __3DS__
static void update_r15_row(int i,void *unused,r15_row_view *out)
{
 ui_card_row_t r={R15_ZERO};
 update_row(i,unused,&r);
 *out=(r15_row_view){ .label=r.label, .value=r.value };
}
#endif
static void update_bottom(void *unused)
{
 (void)unused;
 ui_button_t bar[UI_LOOK_TWO];
 int nbar=update_bar(bar);
#ifdef __3DS__
 r15_bar_card_draw_cb(&update_list,"Updates",bb_app_version(),update_card_notice(),BB_UPDATE_ROWS,update_selected,update_r15_row,NULL,bar,nbar);
#else
 ui_card_t card={.eyebrow="SETTINGS",.eyebrow_right=bb_app_version(),.title="Updates",.notice=update_card_notice()};if(!update_line_bad)ui_card_notice_calm();
 ui_card_draw(&update_list,BB_UPDATE_ROWS,update_selected,update_row,NULL,&card);
 ui_bar_draw(bar,nbar);
#endif
}

static void update_progress_top(void *unused)
{
 (void)unused;
 ui_progress_card_draw("Updating BreadBox...","Keep power on. HOME interrupts the update.",__atomic_load_n(&update_progress,__ATOMIC_ACQUIRE));
}

static void update_progress_bottom(void *unused)
{
 (void)unused;
#ifdef __3DS__
 r15_draw_progress_screen("Updating BreadBox...","Keep power on. HOME interrupts the update.",__atomic_load_n(&update_progress,__ATOMIC_ACQUIRE),false);
#else
 if(theme_is_room())
  ui_progress_draw("Updating BreadBox...","Keep power on. HOME interrupts the update.",__atomic_load_n(&update_progress,__ATOMIC_ACQUIRE));
 else update_progress_top(NULL);
#endif
}
