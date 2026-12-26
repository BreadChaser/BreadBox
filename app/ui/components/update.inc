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

#ifdef __3DS__
BB_COLD_SIZE static BB_MENU_CODE void update_notes_r15_row(int i,void *ud,r15_row_view *out)
{
 const update_notes_view_t *v=ud;
 out->label=v->notes->lines[i];
}
#else
static void update_notes_card_row(int i,void *ud,ui_card_row_t *r)
{
 const update_notes_view_t *v=ud;
 r->label=v->notes->lines[i];
}
#endif
BB_COLD_SIZE static BB_MENU_CODE void update_notes_bottom(void *ud)
{
 update_notes_view_t *v=ud;
#ifdef __3DS__
 r15_bar_card_draw_cb(&v->list,v->header,update_notes_saves_lbl,NULL,(int)v->notes->count,-R15_ONE,update_notes_r15_row,v,update_notes_bar,UI_LOOK_TWO);
#else
 ui_card_t card={.title=v->header,.eyebrow_right=update_notes_saves_lbl};
 ui_card_draw(&v->list,(int)v->notes->count,-UI_LOOK_ONE,update_notes_card_row,v,&card);
 ui_bar_draw(update_notes_bar,UI_LOOK_TWO);
#endif
}
BB_COLD_SIZE static BB_MENU_CODE void update_notes_box(void *ud)
{
 const update_notes_view_t *v=ud;
 if(!v)return;
 ui_desc_t desc={.type=update_notes_eyebrow_lbl,.text=v->top_title,.lines=UI_LOOK_ONE,.typed=true};
 ui_desc_box(&desc);
}
BB_COLD_SIZE static BB_MENU_CODE void update_notes_top(void *ud)
{
 static const ui_destination scene BB_MENU_CONST = {.draw_top=ui_menu_top};
 ui_destination_draw_top(&scene,update_notes_box,ud);
}
