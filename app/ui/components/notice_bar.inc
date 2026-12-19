/* The same footer with a picture instead of words: a signal of three bars, struck out. The footer's own colours. */
static BB_MENU_CODE void notice_bar_signal_draw(int alpha)
{
 C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
 C2D_DrawRectSolid(UI_NOTICE_LEFT,UI_NOTICE_TOP,UI_Z_NOTICE,UI_TOP_SCREEN_WIDTH,UI_NOTICE_HEIGHT,
  theme_alpha(ui_bar_color(UI_COL_NOTICE),alpha));
 C2D_DrawRectSolid(UI_NOTICE_LEFT,UI_NOTICE_TOP,UI_Z_NOTICE,UI_TOP_SCREEN_WIDTH,UI_NOTICE_RULE,
  theme_alpha(theme()->accent[UI_NOTICE_ACCENT],alpha));
 u32 ink=theme_alpha(theme()->heading,alpha);
 float x=UI_NOTICE_INSET,base=UI_NOTICE_TOP+UI_NOTICE_HEIGHT-UI_NOTICE_SIGNAL_PAD;
 for(int i=UI_LOOK_ZERO;i<UI_NOTICE_SIGNAL_BARS;i++) C2D_DrawRectSolid(x+i*UI_NOTICE_SIGNAL_STEP,base-UI_NOTICE_SIGNAL_BAR*(i+UI_LOOK_ONE),UI_Z_NOTICE+UI_Z_STEP,
  UI_NOTICE_SIGNAL_WIDTH,UI_NOTICE_SIGNAL_BAR*(i+UI_LOOK_ONE),ink);
 C2D_DrawLine(x-UI_NOTICE_SIGNAL_OVER,base+UI_NOTICE_SIGNAL_OVER,ink,x+(UI_NOTICE_SIGNAL_BARS-UI_LOOK_ONE)*UI_NOTICE_SIGNAL_STEP+UI_NOTICE_SIGNAL_WIDTH+UI_NOTICE_SIGNAL_OVER,
  base-UI_NOTICE_SIGNAL_BAR*UI_NOTICE_SIGNAL_BARS-UI_NOTICE_SIGNAL_OVER,ink,UI_NOTICE_SIGNAL_STRIKE,UI_Z_NOTICE+UI_LOOK_TWO*UI_Z_STEP);
 C2D_Flush();C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
}
/* Screen-depth information, clear of the room picture's middle. */
static PSX3D_COLD void notice_bar_draw(const char *s,int alpha)
{
 C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
 float size=UI_CARD_ROW_SIZE;
 C2D_DrawRectSolid(UI_NOTICE_LEFT,UI_NOTICE_TOP,UI_Z_NOTICE,UI_TOP_SCREEN_WIDTH,UI_NOTICE_HEIGHT,
  theme_alpha(ui_bar_color(UI_COL_NOTICE),alpha));
 C2D_DrawRectSolid(UI_NOTICE_LEFT,UI_NOTICE_TOP,UI_Z_NOTICE,UI_TOP_SCREEN_WIDTH,UI_NOTICE_RULE,
  theme_alpha(theme()->accent[UI_NOTICE_ACCENT],alpha));
 ui_text_body(UI_NOTICE_INSET,UI_NOTICE_TOP+UI_NOTICE_TEXT_INSET,size,
  theme_alpha(theme()->heading,alpha),UI_TEXT_ALIGN_LEFT,ui_fit_body(s,size,UI_NOTICE_TEXT_WIDTH));
 C2D_Flush();C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
}
