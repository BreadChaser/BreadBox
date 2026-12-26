/* Play controls projected into the LCD. Keep geometry in play-screen coordinates until
 * the last step. The hidden targets are editor affordances, never extra play buttons. */
typedef struct miniature {
 cd_layout_t layout;
 cd_target_t targets[CV_SHOWN_COUNT];
 cd_rect pause,expanded[4];
 int bar_h;
 cv_action_t action[CV_TOUCH_COUNT];
 bool live[CV_TOUCH_COUNT+1],fixed,pen,cartridge;
} miniature;

static cd_rect project(cd_rect lcd,r15_rect r){return cdp_mini(lcd,r.x,r.y,r.w,r.h);}
static cd_rect flat_box(cd_rect lcd,ui_play_rect r){return cdp_mini(lcd,r.x,r.y,r.w,r.h);}
static void add_slot(miniature *m,unsigned slot,cd_rect r)
{
 m->targets[m->layout.n++]=(cd_target_t){CV_TOUCH0+slot,r,r.x+r.w/2,r.y+r.h/2,r.w/2};
}
static __attribute__((noinline)) void mini_build(miniature *m,cd_model *model,const cdp_picture_t *pic,cd_panel_style style)
{
 const control_view_t *v=&model->view;
 const bb_controls *c=v->ctx;
 uint32_t buttons=v->ops->buttons(v);
 bool newer=v->new_model;
 bool fixed=!(buttons&(1u<<CV_TOUCH2)),rail_only=fixed && !c->shoulders;
 bool mirror=style.mirror;
 bool cartridge=(buttons&(1u<<CV_UP))!=0;
 int fps=rail_only?0:cartridge?0:fixed?style.cartridge_fps:style.flat?2:0;
 bool pen=fps!=2;
 cd_rect lcd=pic->lcd;
 const cd_layout_t *base=v->family==CV_FAMILY_SLATE?cd_slate_layout():cd_layout(newer);
 *m=(miniature){.fixed=fixed,.pen=pen,.cartridge=cartridge,.layout={m->targets,base->n}};
 for(unsigned i=0;i<base->n;i++)m->targets[i]=base->t[i];
 if(!fixed)model->layout=&m->layout;
 if(fps==2) {
  m->pause=cdp_mini(lcd,UI_PLAY_DETAIL_MENU_X,UI_PLAY_DETAIL_MENU_Y,UI_PLAY_DETAIL_MENU_W,UI_PLAY_DETAIL_MENU_H);
  if(fixed)return;
 }
 cv_action_t stick;
 bool analog=!fixed && !newer && v->ops->assigned(v,CV_TOUCH_STICK,&stick);
 m->live[CV_TOUCH_COUNT]=analog;
 ui_play_layout flat={.new_model=newer,.left=mirror,.stick=analog};
 r15_play_panel panel={.mirrored=mirror,.ncells=1,.stick=analog,
  .pad=newer?R15_PP_PAD_TALL:R15_PP_PAD_STICK};
 unsigned first=newer?2:0;
 for(unsigned i=first;i<CV_TOUCH_COUNT;i++) {
  if(fixed) {
   m->live[i]=i==4 || (i==5 && c->speed_rewind_row && (!style.running || style.rewind));
   m->action[i].sym=i==4?CV_SYM_FAST_FORWARD:CV_SYM_REWIND;
  } else if((buttons>>(CV_TOUCH0+i))&1u) {
   cv_action_t *a=&m->action[i];
   m->live[i]=v->ops->assigned(v,CV_TOUCH0+i,a);
   if(cartridge) {
    if(a->id==CV_REWIND && (!c->speed_rewind_row || (style.running && !style.rewind)))m->live[i]=false;
   } else if(m->live[i] && pen && style.offered)m->live[i]=style.offered(i,a->id,newer);
  }
  flat.slots[i].visible=m->live[i];
  if(i<4 && m->live[i])panel.shown|=1u<<(i-first);
 }
 /* Full positions reserve editor targets. Live positions draw the real outline. */
 r15_play_panel_geo all={0},live={0};
 ui_play_layout full=flat;
 if(pen) {
  r15_play_panel complete=panel;
  complete.ncells=3;complete.shown=newer?3:15;
  style.panel(&complete,&all);
  panel.ncells+=m->live[4]+m->live[5];
  style.panel(&panel,&live);
  m->pause=project(lcd,live.cells[0]);
  m->bar_h=project(lcd,live.bar).h;
 } else {
  for(unsigned i=first;i<CV_TOUCH_COUNT;i++)full.slots[i].visible=true;
  style.geometry(&full);style.geometry(&flat);
 }
 unsigned next=1,empty=panel.ncells;
 for(unsigned i=4;i<6;i++) {
  if(fixed && !m->live[i])continue;
  if(!fixed && !((buttons>>(CV_TOUCH0+i))&1u))continue;
  cd_rect b;
  if(!pen)b=flat_box(lcd,(m->live[i]?flat:full).slots[i].rect);
  else if(m->live[i]) {
   b=project(lcd,live.cells[next++]);
   if(!fixed && panel.ncells==2 && (buttons&(1u<<(CV_TOUCH0+(i^1)))))b.h-=b.h/3;
  }
  else {
   b=project(lcd,all.cells[empty++]);
   /* A hidden slot shares the editor with a stretched speed cell. Keep
    * its dashed target in the bottom third, clear of the live mark. */
   if(panel.ncells==2) {
    cd_rect speed=project(lcd,live.cells[1]);
    b.h=speed.h/3;b.y=speed.y+speed.h-b.h;
   }
  }
  if(!pen && !m->live[i] && m->live[i^1])b.x+=mirror?-b.w:b.w;
  add_slot(m,i,b);
 }
 if(fixed)return;
 if(!newer && (buttons&(1u<<CV_TOUCH_STICK))) {
  /* Resolve the stick first where its cap overlaps a corner tile. */
  float x=pen?all.cx:UI_PLAY_STICK_CENTER_X,y=pen?all.cy:UI_PLAY_STICK_CENTER_Y;
  int r=analog?R15_PP_WELL_R:R15_PP_CAP_R;
  add_slot(m,CV_TOUCH_COUNT,cdp_mini(lcd,x-r,y-r,r*2,r*2));
 }
 /* A sparse mapping can expand a corner across its hidden neighbours.
  * Outline the actual expanded rectangle, but keep one distinct hit area
  * inside it per mark. Reserve the other quarters for dashed controls. */
 unsigned taken=0;
 cd_rect corners[4];
 if(!newer) {
  for(int i=0;i<4;i++)if(m->live[i]) {
   cd_rect active=pen?project(lcd,live.parts[i]):flat_box(lcd,flat.slots[i].rect);
   m->expanded[i]=active;
   for(int k=0;k<4;k++) {
    int j=i^k;
    cd_rect q=pen?project(lcd,all.parts[j]):flat_box(lcd,full.slots[j].rect);
    if(taken&(1u<<j) || !cdp_has_point(active,q.x+q.w/2,q.y+q.h/2))continue;
    corners[i]=q;taken|=1u<<j;break;
   }
  }
  for(int i=0;i<4;i++)if(!m->live[i])for(int k=0;k<4;k++) {
   int j=i^k;
   if(taken&(1u<<j))continue;
   corners[i]=pen?project(lcd,all.parts[j]):flat_box(lcd,full.slots[j].rect);taken|=1u<<j;break;
  }
 }
 for(unsigned i=first;i<4;i++) {
  cd_rect b;
  if(!newer)b=corners[i];
  else if(pen) {
   b=project(lcd,all.parts[i-first]);
   if(m->live[i])m->expanded[i]=project(lcd,live.parts[i-first]);
  }
  else b=flat_box(lcd,(m->live[i]?flat:full).slots[i].rect);
  if(!pen && newer && !m->live[i] && m->live[i^1])b.x+=!mirror?-(b.w+1):b.w+1;
  add_slot(m,i,b);
 }
}
