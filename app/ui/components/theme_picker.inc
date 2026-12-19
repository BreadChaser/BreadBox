#ifdef __3DS__
static void theme_r15_row(int i, void *ud, r15_row_view *row)
{
 *row = (r15_row_view){ .label = name(i, ud), .value = NULL, .heading = false, .dim = false, .accent_value = false };
}
#else
static void theme_sheet_row(int i,void *ud,ui_card_row_t *row)
{
 *row=(ui_card_row_t){.label=name(i,ud),.icon=theme_get(i)->icon};
}
#endif

// Shared theme picker presentation; content/state are provided by its controller.
PSX3D_COLD void theme_picker_draw(const flist_t *list, int selected, int committed)
{
 const theme_t *th = theme();
 int count = theme_count();
 (void)committed;
 ui_trace_picker(list,count,selected,name);
 static const ui_button_t bar[] = {{KEY_B, "Cancel", UI_ICON_BACK, false}, {KEY_A, "Select", UI_ICON_CHECK, false}};
#ifdef __3DS__
 C2D_Image preview;
 bool has_preview = theme_assets_image(BB_THEME_TEX_PREVIEW, &preview);
 r15_bar_card_draw_cb_max(list, "Appearance", "SETTINGS", NULL, count, selected,
                          has_preview ? R15_THEME_PICKER_MAX_ROWS : R15_ZERO,
                          theme_r15_row, NULL, bar, UI_LOOK_TWO);
 if (has_preview) {
  r15_frame_geo frame;
  r15_frame_active(&frame);
  float px = frame.content.x + (frame.content.w - UI_THEME_PREVIEW_W) * R15_HALF_F;
  float py = frame.content.y + frame.content.h - UI_THEME_PREVIEW_H - UI_THEME_PREVIEW_PAD * UI_LOOK_TWO;
  C2D_DrawRectSolid(px-UI_THEME_PREVIEW_PAD,py-UI_THEME_PREVIEW_PAD,
   UI_THEME_PREVIEW_Z-UI_Z_STEP,UI_THEME_PREVIEW_W+UI_THEME_PREVIEW_PAD*UI_LOOK_TWO,
   UI_THEME_PREVIEW_H+UI_THEME_PREVIEW_PAD*UI_LOOK_TWO,th->card_top);
  C2D_DrawImageAt(preview,px,py,UI_THEME_PREVIEW_Z,NULL,
   UI_THEME_PREVIEW_W/(float)preview.subtex->width,UI_THEME_PREVIEW_H/(float)preview.subtex->height);
 }
#else
 if(theme_is_room()) {
  const ui_card_t card={.title="Appearance"};
  ui_card_draw(list,count,selected,theme_sheet_row,NULL,&card);
 } else {
  scene_draw(true);
  ui_list_draw(list, count, selected, name, NULL, NULL, th->accent[3], NULL);
  for(int i=0;i<count;i++) {
  float y=UI_LIST_TOP+(i-list->scroll)*UI_LIST_ROW;
  if(y<UI_LIST_TOP || y+UI_LIST_ROW>BAR_TOP || !theme_get(i)->icon)continue;
  u32 ink=i==selected?theme_row(th,1,UI_ALPHA_OPAQUE):theme_row(th,0,UI_ALPHA_OPAQUE);
  ui_icon_draw(theme_get(i)->icon,UI_PICKER_ICON_X,y+UI_LIST_ROW/2,UI_PICKER_ICON_SIZE,ink,th->card_bottom);
  }
 }
 ui_bar_draw(bar, 2);
#endif
}
