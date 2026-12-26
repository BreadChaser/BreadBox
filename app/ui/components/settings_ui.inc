#ifdef __3DS__
#include "ui_font.h"
/* Drawing and hit testing share the same two rectangles, including a mirrored rail. */
int r15_scope_tabs(const char *name,const char *abbr,bool system,bool focus,int tx,int ty)
{
 const bb_theme_pack *pack=theme_pack_active();
 r15_frame_geo frame;
 r15_frame_active(&frame);
 const bb_theme_colors *col=&pack->colors;

 float x=frame.content.x+R15_SCOPE_GAP;
 float w=frame.content.w-R15_SCOPE_GAP*R15_TWO_F-(doodle_pencil_shown()?R15_SCR_DOODLE_RESERVE:R15_ZERO);
 float split=(w-R15_SCOPE_GAP)*R15_SCOPE_LEFT;
 float top=frame.content.y;
 for(int i=R15_ZERO;i<=R15_ONE;i++){
  r15_rect box={i?x+split+R15_SCOPE_GAP:x,top,i?w-split-R15_SCOPE_GAP:split,R15_SCOPE_HEIGHT};
  if(!name){
   if(tx>=box.x && tx<box.x+box.w && ty>=top && ty<top+box.h)return i;
   continue;
  }
  bool active=system==(i!=R15_ZERO);
  if(active && focus)r15_chrome_draw_highlight_at(pack,&box,R15_SCR_Z_PILL);
  box.y+=R15_SCOPE_GAP;box.h-=R15_SCOPE_GAP*R15_TWO_F;
  bool filled=active && !focus;
  u32 text=filled?col->surface:col->ink;
  if(filled)C2D_DrawRectSolid(box.x,box.y,R15_SCR_Z_PILL,box.w,box.h,col->ink);
  if(!filled){
   float g=active?R15_TWO_F:R15_SCR_OUTLINE_W;
   C2D_DrawRectSolid(box.x,box.y,R15_SCR_Z_BADGE,box.w,g,col->ink);
   C2D_DrawRectSolid(box.x,box.y+box.h-g,R15_SCR_Z_BADGE,box.w,g,col->ink);
   C2D_DrawRectSolid(box.x,box.y,R15_SCR_Z_BADGE,g,box.h,col->ink);
   C2D_DrawRectSolid(box.x+box.w-g,box.y,R15_SCR_Z_BADGE,g,box.h,col->ink);
  }
  float size=R15_SCR_SUB_FONT;
  float room=box.w-R15_SCOPE_GAP*R15_TWO_F-R15_SCOPE_CHECK;
  const char *label=i?name:"This game";
  if(i && abbr && *abbr && ui_body_width(size,label)>room)label=abbr;
  float width=ui_body_width(size,label);
  if(width>room){size*=room/width;width=room;}
  float left=box.x+(box.w-width+(active?R15_SCOPE_CHECK:R15_ZERO))*R15_HALF_F;
  float cy=box.y+box.h*R15_HALF_F;
  if(active){
   float a=left-R15_SCOPE_CHECK,g=R15_SCOPE_GAP;
   C2D_DrawLine(a,cy,text,a+g,cy+g,text,R15_TWO_F,R15_SCR_Z_BADGE);
   C2D_DrawLine(a+g,cy+g,text,left-R15_TWO_F,cy-g,text,R15_TWO_F,R15_SCR_Z_BADGE);
  }
  float sy=UI_TEXT_CENTRED_TOP(cy,size);
  ui_text_body(left,sy,size,text,C2D_WithColor,label);
 }
 return -R15_ONE;
}

#endif
/* Shared card/tag composition. Settings adapters never draw frontend surfaces. */
static void card_row(int index,void *ud,ui_card_row_t *out)
{
 settings_state *s=ud;bb_settings_row *r=&s->rows[index].row;bool head=r->kind==BB_ROW_HEADING;
 *out=(ui_card_row_t){.label=r->label,.value=head?NULL:shown_value(&s->rows[index]),.source=r->source,.tone=UI_TONE_SOFT,
  .heading=head,.arrows=row_in_place(r)};
}
/* The card's frame: the current page's title on the red rule (a game's own Settings: the game). */
static void settings_card(settings_state *s,ui_card_t *card)
{
 *card=(ui_card_t){.eyebrow=s->context.game?"THIS GAME":"SETTINGS",.title=page_title(s),
  .notice=s->count && *s->rows[level(s)->selected].row.notice?s->rows[level(s)->selected].row.notice:""};   /* a real notice only */
}
static inline r15_row_view settings_screen_row(const settings_state *s,int i)
{
 const bb_settings_row *r=&s->rows[i].row;
 if(r->id==APP_FORWARDER)return bb_forwarder_shortcut_row(BB_CARD_SHORTCUT_NEW);
 const bool head=r->kind==BB_ROW_HEADING;
 return (r15_row_view){r->label,head?NULL:shown_value(&s->rows[i]),head,r->read_only,false};
}
static BB_MENU_CODE void draw_bottom(void *ud)
{
 settings_state *s=ud;settings_level *l=level(s);
#if R15_SAVE_SLOTS
 settings_save_slots_value(s);
#endif
 ui_card_t card;settings_card(s,&card);
 if(!s->context.running)doodle_page_next();   /* the page's own drawing, under its rows (doodle.h) */
#ifdef __3DS__
 r15_row_view r15_rows[SETTINGS_ROWS];
 int count=s->count>SETTINGS_ROWS?SETTINGS_ROWS:s->count;
 for(int i=R15_ZERO;i<count;i++) {
  r15_rows[i]=settings_screen_row(s,i);
 }
 const bb_settings_row *f=count>R15_ZERO?&s->rows[l->selected].row:NULL;
 const char *primary=primary_label(f);
 int scroll=l->selected>=R15_SETTINGS_VISIBLE_ROWS?l->selected-R15_SETTINGS_VISIBLE_ROWS+R15_ONE:R15_ZERO;
 bool tabs=scope_available(s);
 r15_draw_settings_screen(tabs?NULL:card.title,tabs?NULL:card.eyebrow,s->scope_focus?NULL:primary,!s->scope_focus && f && !f->read_only && f->can_clear,
                          s->context.game?"Inherit":"Default",reset_scope(s),
                          r15_rows,count,scroll,s->scope_focus?-R15_ONE:l->selected);
 if(tabs)bb_scope_draw();
 ui_card_mark_drawn(&s->list,s->count,l->selected);
 doodle_layer(UI_CARD_Z_DOODLE_R15);   /* the page's drawing and the pencil, over the Round 15 screen (doodle.h) */
#else
 ui_card_draw(&s->list,s->count,l->selected,card_row,s,&card);
 ui_button_t bar[UI_BAR_MAX];int nbar=settings_bar(s,bar);ui_bar_draw(bar,nbar);
#endif
}
/* Where you are, on the oscilloscope's glass in the room: "Settings", "Customize", "PlayStation · Picture"
   (on a system's list, the section of the focused row: its heading may have scrolled away). With short names
   the system is its abbreviation ("GBA · Cartridge"): the glass takes about 22 characters. */
static const char *settings_path(settings_state *s,bool short_names)
{
 const settings_level *l=level(s);
 const char *section=s->count && l->selected<s->count?s->rows[l->selected].row.section:"";
 bool named=section && *section && strcmp(section,"More");
 const char *name=l->system?(short_names && l->system->short_name?l->system->short_name:l->system->name):"";
 if(l->page==PAGE_SYSTEM && l->system && named)snprintf(s->scope,sizeof(s->scope),"%s · %s",name,section);
 else if(l->page==PAGE_ADVANCED && l->system)snprintf(s->scope,sizeof(s->scope),"%s · %s",name,named?section:"Advanced");
 else snprintf(s->scope,sizeof(s->scope),"%s",page_title(s));
 return s->scope;
}
/* The path for a glass gw wide: the full names when they fit at the context floor, else the short ones. */
static const char *settings_path_fit(settings_state *s,float gw)
{
 const char *path=settings_path(s,false);
 return ui_text_width(NULL,UI_FONT_CONTEXT,path)<=gw?path:settings_path(s,true);
}
BB_MENU_CODE static void settings_tag_row(settings_state *s)
{
 const bb_settings_row *focus=&s->rows[level(s)->selected].row;
 ui_card_row_t r,drawn;card_row(level(s)->selected,s,&drawn);r=drawn;r.value=focus->value;   /* the slip says the value alone, not its ">" */
 ui_desc_t desc={.lines=s->desc_lines,.typed=s->desc_typed,.note=s->desc_note};
 char sentence[UI_SETTINGS_DESC_CAP];
 if(s->from_game && !s->context.game && focus->tag_note && !strncmp(focus->tag_note,"Source: ",sizeof("Source: ")-R15_ONE)){
  desc.type=focus->tag_note;
  desc.text=row_tag_text(focus,sentence,sizeof(sentence));
 }else if(focus->describe_long_value){
  /* Keep the BIOS description visible when the name fits on its own line. */
  desc.text=row_tag_text(focus,sentence,sizeof(sentence));
  if(ui_card_row_cut(&drawn)){
   if(desc.text && r.value && ui_text_width(NULL,UI_FONT_CONTEXT,r.value)<=UI_VALUE_CARD_W-UI_VALUE_CARD_PAD*UI_LOOK_TWO)desc.type=r.value;
   else {desc.text=NULL;ui_desc_box(&desc);ui_value_card(r.label,r.value,s->value_page);return;}
  }
 }else{
  if(ui_card_row_cut(&drawn)){ui_desc_box(&desc);ui_value_card(r.label,r.value,s->value_page);return;}
  desc.text=row_tag_text(focus,sentence,sizeof(sentence));desc.type=focus->tag_note;
 }
 desc.cost=bb_text_cost(focus->desc_key,focus->value,g_new3ds,&desc.cost_text);
 ui_desc_box(&desc);
}
/* The lit choice's description on the slip, as the row's own box says it (a picker over a row without text: nothing). */
BB_MENU_CODE static void picker_tag(settings_state *s)
{
 const value_picker *p=s->picker;
 const char *key=p->desc_key && p->desc_key(s->pick_selected,p->ud)?p->desc_key(s->pick_selected,p->ud):p->key;
 if(!key)return;
 bb_settings_row row={.desc_key=key,.value=p->label(s->pick_selected,p->ud),.kind=BB_ROW_VALUE};
 char sentence[UI_SETTINGS_DESC_CAP];
 ui_desc_t desc={.text=row_tag_text(&row,sentence,sizeof(sentence)),.lines=s->pick_lines};
 ui_desc_box(&desc);
}
static void scope_tag(void *ud)
{
 settings_state *s=ud;
 if(s->from_game && !s->context.running){ui_tag_t tag={.title=s->title};ui_tag(&tag,UI_SETTINGS_TAG_X,UI_SETTINGS_TAG_Y);}
}
BB_MENU_CODE static void settings_tag(void *ud)
{
 settings_state *s=ud;
 bool scope=!((s->from_game && !s->context.running) || (s->scene && s->scene_visibility<=0));
 if(scope && s->scene && theme_is_room()) {
  float gx=UI_SETTINGS_SCOPE_X,gy=UI_SETTINGS_SCOPE_Y,gw=UI_SETTINGS_SCOPE_W,cx,cy,w;
  if(room_scene_anchor_screen("slabel",&cx,&cy,&w)){gx=cx;gy=cy;gw=fminf(w*UI_SETTINGS_SCOPE_SPAN,UI_SETTINGS_SCOPE_MAX_W);}
  const char *path=settings_path_fit(s,gw);
  float size=UI_SETTINGS_SCOPE_SIZE,sw=ui_text_width(NULL,size,path);
  if(sw>gw)size=fmaxf(UI_FONT_CONTEXT,size*gw/sw);
  ui_text_ex(NULL,gx,gy-size*15,size,
   theme_alpha(UI_COLOR_SCOPE_PHOSPHOR,(int)(255*s->scene_visibility)),C2D_AlignCenter,
   ui_fit(path,size,gw));
 }
 /* The game's tag where a game is in context (a running game's pause scene draws its own); then the focused row's
    description in the box along the foot (START and the old Help row are gone: the description is the one place a
    setting is explained). A row the card cuts ("...": a long folder, a key combo) shows its whole text on the paper slip. */
 scope_tag(s);
 if(s->picker)picker_tag(s);
 else if(s->count>0 && !s->scope_focus)settings_tag_row(s);
}
static void draw_top(void *ud)
{
 settings_state *s=ud;
 ui_destination_draw_top(s->scene?s->scene:&s->backdrop,settings_tag,s);
}
/* The picker's card: every choice, the saved one marked "Active", Cancel / Select (/ Default) along the foot. */
static const char *picker_name(int i,void *ud){settings_state *s=ud;return s->picker->label(i,s->picker->ud);}
static const char *picker_mark(int i,void *ud){settings_state *s=ud;return i==s->picker->current?"Active":NULL;}
#ifdef __3DS__
static void picker_r15_row(int i,void *ud,r15_row_view *out)
{*out=(r15_row_view){.label=picker_name(i,ud),.value=picker_mark(i,ud),.accent_value=true};}
#else
static void picker_card_row(int i,void *ud,ui_card_row_t *out)
{*out=(ui_card_row_t){.label=picker_name(i,ud),.value=picker_mark(i,ud),.tone=UI_TONE_SOFT};}
#endif
static void picker_bottom(void *ud)
{
 settings_state *s=ud;const value_picker *p=s->picker;
 ui_button_t bar[PICKER_BAR_MAX];int n=picker_bar(p,bar);
#ifdef __3DS__
 r15_bar_card_draw_cb_max(&s->pick_list,p->title,"SETTINGS",NULL,p->count,s->pick_selected,R15_ZERO,picker_r15_row,s,bar,n);
#else
 const ui_card_t card={.eyebrow="SETTINGS",.title=p->title};
 ui_card_draw(&s->pick_list,p->count,s->pick_selected,picker_card_row,s,&card);
 ui_bar_draw(bar,n);
#endif
}
static void settings_picker_present(settings_state *s){ui_begin();ui_page_present(false,draw_top,picker_bottom,s);}
static void appearance_bottom(void *ud)
{
 settings_state *s=ud;theme_picker_draw(s->appearance_list,s->appearance_selected,s->appearance_previous);
}
void settings_appearance_present(settings_state *s,flist_t *list,int selected,int previous)
{
 s->appearance_list=list;s->appearance_selected=selected;s->appearance_previous=previous;
 ui_begin();ui_page_present(false,draw_top,appearance_bottom,s);
}
