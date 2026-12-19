BB_MENU_CODE void bb_setup_draw_selected_cover(int game)
{
 int percent;
 unsigned ahead;
 bb_cover_status status;
 if(!covers_selected_status(game,&status,&percent,&ahead))return;
 if(status==BB_COVER_READY)return;
 char label[sizeof(((bb_art_transfer *)0)->title)];
 if(status==BB_COVER_GETTING && percent>=0)snprintf(label,sizeof(label),"Getting box art %d%%",percent);
 else if(status==BB_COVER_QUEUED)snprintf(label,sizeof(label),"Queued: %u ahead",ahead);
 else{
  const char *const labels[]={"","Box art queued","Getting box art","Box art waiting for internet","No box art found"};
  snprintf(label,sizeof(label),"%s",labels[status]);
 }
 const float right=UI_TOP_SCREEN_WIDTH-UI_SETUP_COVER_PAD;
 const float width=ui_text_width(NULL,UI_TEXT_FLOOR,label)+UI_SETUP_COVER_INSET;
 C2D_DrawRectSolid(right-width,UI_SETUP_COVER_TOP,UI_Z_NOTICE,width,UI_SETUP_COVER_HEIGHT,theme()->surface);
 ui_text_ex(NULL,right-UI_SETUP_COVER_PAD,UI_PAPER_TOP(UI_SETUP_COVER_TOP+UI_SETUP_COVER_HEIGHT-UI_SETUP_COVER_BASELINE,UI_TEXT_FLOOR),UI_TEXT_FLOOR,
            theme()->text_bright,C2D_AlignRight,label);
}
