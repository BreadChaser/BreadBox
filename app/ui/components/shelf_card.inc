// The Room game card's drawing (shelf_card.c): the row's games as ink bars on the ruled sheet, the letter tabs,
// the selected game's facts. Every place and size comes from ui_style.h and letter_cell().
#define ART_Z UI_CARD_Z_SELECT

// One bar per game, one filled rectangle each: feet on the second ruled line, the tallest box reaching just
// under the line above, the others in a light pencil and the selected game in full ink.
PSX3D_COLD void shelf_card_sketch(const shelf_view *v)
{
 paper_t p;
 ui_card_paper(&p);
 const shelf_row *row=&v->rows[v->row];
 const float floor_y=UI_ROOM_SKETCH_FLOOR,len=bb_library_strip_length(row);
 const u32 pencil=theme_alpha(p.soft,UI_ROOM_SKETCH_PENCIL);
 float tallest=UI_LOOK_ZERO;
 for(int i=UI_LOOK_ZERO;i<row->n;i++)tallest=fmaxf(tallest,row->box[i].h);
 for(int i=UI_LOOK_ZERO;i<row->n;i++) {
  const shelf_box *b=&row->box[i];
  const bool on=i==v->sel[v->row];
  const float x=shelf_scene_strip_position(row,b->x-b->t/UI_LOOK_TWO),w=fmaxf(UI_PAPER_RULE_PX,b->t/len*UI_ROOM_SKETCH_W-UI_PAPER_RULE_PX);
  const float share=tallest>UI_LOOK_ZERO?b->h/tallest:UI_LOOK_ONE;
  const float h=floorf(UI_ROOM_SKETCH_TALL*fmaxf(UI_ROOM_SKETCH_SHORT,fminf(UI_LOOK_ONE,share)));
  C2D_DrawRectSolid(x,floor_y-h,ART_Z,w,h,on?p.ink:pencil);
 }
 C2D_DrawRectSolid(UI_ROOM_SKETCH_X,floor_y,ART_Z,UI_ROOM_SKETCH_W,UI_ROOM_SKETCH_PLANK,p.ink);
}

// The letter tabs; false when this card shows none (another order, a box out, an empty row).
PSX3D_COLD bool shelf_card_letters(const shelf_view *v, ui_text_fn text)
{
 if(!shelf_card_letters_on(v))return false;
 paper_t p;
 ui_card_paper(&p);
 shelf_card_letters_t l;
 letters_of(v,&l);
 const float size=UI_ROOM_LETTER_SIZE,cap=size*UI_ROOM_TITLE_CAP;
 for(int i=UI_LOOK_ZERO;i<l.shown;i++) {
  float x,y,w,h;
  const bool on=l.from+i==l.cur;
  letter_cell(i,on,&x,&y,&w,&h);
  char name[UI_LOOK_TWO];
  letter_name(l.letter[l.from+i],name);
  C2D_DrawRectSolid(x,y,ART_Z,w,h,on?p.ink:p.edge);
  if(!on)C2D_DrawRectSolid(x,y,ART_Z,UI_PAPER_RULE_PX,h,p.lines);
  text(libui_font(),x+w/UI_LOOK_TWO,UI_PAPER_TITLE_TOP(y+(h+cap)/UI_LOOK_TWO,size),size,on?p.paper:p.ink,C2D_AlignCenter,name);
 }
 return true;
}

// One line of text standing on a ruled line, fitted to width (smaller, then cut, never micro text).
static PSX3D_COLD void line_on_rule(ui_text_fn text, float x, float line, float width, u32 ink, const char *s)
{
 float scale;
 const char *t=ui_fit_ex(NULL,s,UI_TEXT_FLOOR,UI_TEXT_FLOOR,width,&scale);
 if(t[UI_LOOK_ZERO])text(NULL,x,UI_PAPER_TOP(line,scale),scale,ink,UI_LOOK_ZERO,t);
}

// The selected game's title on the red rule: one line, scrolling inside its box when it is too long (ui_marquee.h);
// only the box's columns show while it is drawn.
PSX3D_COLD void shelf_card_title_draw(const shelf_view *v, ui_text_fn text)
{
 const shelf_row *row=&v->rows[v->row];
 if(!row->n)return;
 paper_t p;
 ui_card_paper(&p);
 const ui_marquee_t *t=shelf_card_title(v);
 const bool scrolls=t->text_w>t->box_w;
 if(scrolls)ui_card_clip_columns(UI_CARD_TEXT_X,UI_CARD_TEXT_X+t->box_w);
 text(t->font,UI_CARD_TEXT_X-ui_marquee_offset(t,v->t),UI_PAPER_TITLE_TOP(UI_ROOM_CARD_RULE_Y,t->size),t->size,p.ink,UI_LOOK_ZERO,
      row->box[v->sel[v->row]].title);
 if(scrolls)ui_card_clip_sheet();
}

// The selected game's play time and last day on the two lines under the bars, always; a notice or hint, when there
// is one, on the line under them.
PSX3D_COLD bool shelf_card_details(const shelf_view *v, ui_text_fn text, const char *note, u32 note_ink)
{
 const shelf_row *row=&v->rows[v->row];
 if(!row->n)return false;
 paper_t p;
 ui_card_paper(&p);
 const char *one,*two;
 const int n=shelf_card_facts_shown(&row->box[v->sel[v->row]],time(NULL),&one,&two);
 line_on_rule(text,UI_ROOM_SKETCH_X,UI_ROOM_FACTS_Y,UI_ROOM_FACTS_W,p.ink,one);
 if(n>UI_LOOK_ONE)line_on_rule(text,UI_ROOM_SKETCH_X,UI_ROOM_FACTS_Y+UI_CARD_ROW,UI_ROOM_FACTS_W,p.ink,two);
 if(!note)return false;
 float width=shelf_card_letters_on(v)?UI_ROOM_FACTS_W:UI_ROOM_TITLE_W1;
 if (note != v->notice) {
  line_on_rule(text,UI_ROOM_SKETCH_X,UI_ROOM_NOTE_Y,width,note_ink,note);
  return false;
 }
 ui_fit_line lines[UI_LOOK_TWO];
 float size;
 int count=ui_fit_lines(NULL,note,UI_TEXT_FLOOR,UI_TEXT_FLOOR,width,UI_LOOK_TWO,lines,&size);
 for(int i=UI_LOOK_ZERO;i<count;i++)
  text(NULL,UI_ROOM_SKETCH_X,UI_PAPER_TOP(UI_ROOM_NOTE_Y+i*UI_CARD_ROW,size),size,note_ink,UI_LOOK_ZERO,lines[i]);
 return count>UI_LOOK_ONE;
}

BB_MENU_CODE bool shelf_r15_draw_bottom(const shelf_view *v)
{
#ifdef __3DS__
 if (!v) return false;
 const bool fresh = v->notice && v->notice[UI_LOOK_ZERO] && v->t - v->notice_t < UI_LOOK_NOTICE_TIME;
 char count_buf[UI_ROOM_FACTS_MAX];
 if (search_draw(v)) return true;
 if (v->level == SHELF_ALL) {
  // The Collection wall: one clean row per shelf, the whole collection's size as the eyebrow.
  shelf_wall_ctx wctx = { .v = v };
  ui_button_t bar[SHELF_WALL_BUTTONS];
  memcpy(bar, shelf_wall_bar, sizeof(bar));
  if (v->total >= SEARCH_MIN_GAMES && !search_wall_index(v))
   bar[UI_LOOK_ZERO] = (ui_button_t){KEY_A, search_label(), UI_ICON_SEARCH, false};
  ui_format_games(count_buf, sizeof(count_buf), v->total);
  r15_bar_card_draw_cb(NULL, "Collection", count_buf, fresh ? v->notice : NULL,
                       v->nrows + (v->total >= SEARCH_MIN_GAMES), search_wall_index(v), shelf_wall_row, &wctx,
                       bar, SHELF_WALL_BUTTONS);
  if (v->total >= SEARCH_MIN_GAMES) search_mark(true);
  return true;
 }
 const shelf_row *row = &v->rows[v->row];
 const shelf_box *b = row->n > UI_LOOK_ZERO ? &row->box[v->sel[v->row]] : NULL;
 Tex3DS_SubTexture sub;
 C3D_Tex *cov_tex = (b && b->cover >= UI_LOOK_ZERO) ? covers_get(b->cover, &sub) : NULL;
 C2D_Image cov_img = { cov_tex, &sub };
 const bool has_snap = b && (b->seconds > UI_LOOK_ZERO || b->last >= UI_CLOCK_EARLIEST);
 r15_art_source art_src = (has_snap && cov_tex != NULL) ? R15_ART_SNAPSHOT
                         : (cov_tex != NULL) ? R15_ART_COVER : R15_ART_SKETCH;
 const void *img_ptr = cov_tex ? (const void *)&cov_img : NULL;
 const bool card_out = v->pto == UI_LOOK_ONE || v->pull > UI_LOOK_OUT_THRESHOLD;
 if (card_out && b) {
  bool occ[R15_SLOT_PILL_COUNT] = { false, false, false };
#if R15_SAVE_SLOTS
  shelf_card_slots(b, occ);   /* the game's Slots.ini, read off the menu thread (never a disk guess) */
  char slot_val[UI_ROOM_FACTS_MAX];
#endif
  const char *postcards = bb_card_postcards_value(b, shelf_card_launch_slot(&shelf_slots));
  r15_row_view gc_rows[R15_GC_ROWS_MAX] = {
   { "Continue", ">", false, false, true },
   { "Play from postcard", postcards, false, *postcards != '>', false },
#if R15_SAVE_SLOTS
   bb_save_slots_row(slot_val, sizeof(slot_val), shelf_slots.displayed),
#endif
   bb_forwarder_shortcut_row(BB_CARD_SHORTCUT_NEW),
  };
  r15_draw_game_card_screen(b->title, art_src, img_ptr, shelf_slots.displayed, occ, b->fav,
                            gc_rows, shelf_card_rows(), shelf_game_card_row);
  return true;
 }
 // The System Shelf: the chosen game on its taped cover (never badged a save slot here), its title
 // and facts on the ruled lines under the cover, the shelf's games as a list, and the scrolling
 // A-Z thumb index beside the list.
 const char *one = "", *two = "";
 if (b) shelf_card_facts_shown(b, time(NULL), &one, &two);
 ui_format_games(count_buf, sizeof(count_buf), row->n);
 uint32_t mask = UI_LOOK_ZERO;
 int active_letter = -UI_LOOK_ONE;
 bool has_az = shelf_card_letters_on(v);
 if (has_az && row->n > UI_LOOK_ZERO) {
  int first[BB_LETTERS];
  bb_library_letters(row, first);
  for (int i = UI_LOOK_ZERO; i < BB_LETTERS && i < R15_AZ_COUNT; i++) {
   if (first[i] >= UI_LOOK_ZERO) mask |= ((uint32_t)UI_LOOK_ONE << i);
  }
  active_letter = b ? bb_library_letter(b->title) : -UI_LOOK_ONE;
 }
 r15_draw_shelf_screen(row->name, fresh ? v->notice : count_buf,
                       art_src, img_ptr, R15_ZERO,
                       b ? b->title : row->name, one,
                       row->n > UI_LOOK_ZERO, b && b->fav, true,
                       has_az, active_letter, mask,
                       NULL, shelf_one_row, (void *)row,
                       row->n, row->n > UI_LOOK_ZERO ? v->sel[v->row] : -UI_LOOK_ONE);
 return true;
#else
 (void)v;
 return false;
#endif
}

#ifdef __3DS__
// First rule below the header, relative to the active pack and flipped rail.
void search_mark(bool wall)
{
 const bb_theme_pack *pack = theme_pack_active();
 r15_frame_geo frame;
 r15_frame_active(&frame);
 float x = frame.content.x + (wall ? frame.content.w - UI_SEARCH_RIGHT : UI_SEARCH_LEFT);
 float y = pack->bottom.rule_offset_y + pack->bottom.row_height * UI_LOOK_HALF - UI_SEARCH_RADIUS + UI_LOOK_TWO;
 r15_search_icon(x, y, pack->colors.ink);
}
#endif
