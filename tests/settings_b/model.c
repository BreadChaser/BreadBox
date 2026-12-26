/* Production Settings shell: the page tree, navigation, Y scopes, the shared card's highlighter and the GBA settings
   flicker regression, against a fake two-system registry and the real ui.c / ui_mark.c. */
#define APP_BREADBOX
#define HOST_CUSTOM_SESSION
#define SETTINGS_NAV_TEST
#define main harness_main
#define aptMainLoop host_apt_main_loop
#include "../app/host/check.c"
#undef aptMainLoop
#undef main
#include "bb_registry.h"
#include "room.h"
void bb_background_work_open(void (*top)(void *),void *context){assert(top && context);}
#include "../../app/ui/theme_picker.c"
static bool platform_closing;
static bool (*settings_apt_hook)(void);
bool aptShouldClose(void){return platform_closing;}
bool aptMainLoop(void){return settings_apt_hook?settings_apt_hook():host_apt_main_loop();}
static bool room_available=true,room_loaded;
static int room_opens,bookcases,shelf_prepares;
bool ui_wants_3d;
bool video_room_3d(void){return true;}
bool room_scene_open(void){room_opens++;return room_loaded=room_available;}
const room_file *room_scene_file(void){static const room_file file={0};return room_loaded?&file:NULL;}
void room_scene_release(void){room_loaded=false;}
bool room_scene_style(const char *id){assert(room_loaded && !strcmp(id,theme()->id));return true;}
void room_scene_library_follow(bool now){assert(room_loaded && now);bookcases++;}
bool shelf_scene_prepare(void){assert(room_loaded);shelf_prepares++;return true;}
void shelf_scene_release(void){}
#include "../../app/ui/menu_look.c"
static bool accept_customize_reset;
static int descriptor_answer;
static unsigned descriptor_cleared;
static void clear_descriptor(unsigned i){descriptor_cleared|=1u<<i;}
static bool customize_reset(const char *name,const char *text,const char *action,bool game)
{
 if(descriptor_answer){
  assert(!strcmp(action,"A  Reset"));
  assert(!strcmp(name,"Reset settings?"));
  assert(strstr(text,"Saves and postcards are kept."));
  return descriptor_answer>0;
 }
 if(!accept_customize_reset)return ui_confirm_destructive_action(name,text,action,game);
 assert(!strcmp(name,"Reset Customize?") && !strcmp(action,"A  Reset") && !game);
 return true;
}
static unsigned input_without_gpu;
static void settings_test_input(void)
{
 input_without_gpu+=host_gpu_lost;
 input_poll();
}
#define input_poll settings_test_input
#define ui_confirm_destructive_action customize_reset
#include "../../app/settings/settings_ui.c"
#undef ui_confirm_destructive_action
#undef input_poll
bool cheats_widescreen(bool on){(void)on;return false;}
bool ps1_3d_available(void){return g_new3ds;}
void sfx_play(int n){ui_trace_sound(n);}void sfx_now(int n){ui_trace_sound(n);}void sfx_default(int n){ui_trace_sound(n);}void sfx_cancel(void){}void sfx_flush(void){}void sfx_new_frame(void){}void sfx_page_turn(void){}
void sfx_card_closes(void){}bool sfx_close_said(void){return false;}bool sw_framelog;
static bool opened,paging_inputs;static int resets,cleared,changed;
static bool count_lifecycle,lose_gpu_on_change;
static unsigned ops_opened,ops_read,ops_changed,ops_closed;
static char paging_label[128],paging_value[160];
static bool open_test(const bb_settings_context *c){if(count_lifecycle){assert(!host_gpu_lost && !platform_closing);ops_opened++;}opened=c->game;return true;}
/* rows 0..3: Picture / Controls; rows 4..5: the Advanced page's Speed section */
static unsigned count_test(void){return 6;}
static bool read_test(unsigned i,bb_settings_row *r){
 if(count_lifecycle){assert(!host_gpu_lost && !platform_closing);ops_read++;}
 static const char *labels[]={"Inherited","Tested","Equal but overridden","Shared shortcut","Frameskip","CPU speed"};
 if(i>=6)return false;
 *r=(bb_settings_row){.id=(int)i,.section=i<2?"Picture":i<4?"Controls":"Speed",.label=labels[i],.value="Off",.desc_key="gba.rewind",.source=(bb_setting_source)(i%4+1),.can_clear=true,.advanced=i>=4};
 if(paging_inputs && !i){r->label=paging_label;r->value=paging_value;r->kind=BB_ROW_VALUE;}return true;
}
static void change_test(int id,int d){
 if(count_lifecycle){assert(!host_gpu_lost && !platform_closing);ops_changed++;if(lose_gpu_on_change)host_gpu_lost=true;}
 changed=id+d;if(paging_inputs)strcpy(paging_value,"Changed");
}
static void clear_test(int id){cleared=id;}
static void reset_test(bb_settings_reset scope){resets=scope+1;}
static void close_test(void){if(count_lifecycle)ops_closed++;}
static bool resume_requested=true;
static bool request_resume(void){return resume_requested;}
static const bb_cheat_ops test_cheats={0};
static const bb_cheat_ops *seen_cheats;
bool bb_cheats_ui(const bb_cheat_ops *ops,bool game){assert(game);seen_cheats=ops;return true;}
void music_update(void){}
void breadbox_import_start(bool b){(void)b;}
void bb_credits_run(void){}
void bb_install_help_run(void){}
static int welcome_opened;static bool welcome_x;   /* X on the tour's games card */
bool bb_welcome_open(void){welcome_opened++;return welcome_x;}
const char *bb_update_preference(void){return "Automatic";}
static int updates_opened;
void bb_update_settings(void){updates_opened++;}
static const bb_settings_ops test_ops={open_test,count_test,read_test,change_test,clear_test,reset_test,close_test,request_resume};
static const bb_system_t one={.id="one",.name="First system",.settings_model=&test_ops,.cheats=&test_cheats};
static const bb_system_t two={.id="two",.name="Second system",.settings_model=&test_ops,.cheats=&test_cheats};
static const bb_system_t bare={.id="bare",.name="No settings"};
const bb_system_t *const bb_systems[]={&one,&two,&bare};const unsigned bb_system_count=3;
bool room_show_hands;
bool bb_session_active(void){return false;}
const bb_system_t *bb_session_system(void){return &one;}
u32 dev_ui_keys_take(void){return 0;}
static unsigned parent_frames;
static void parent_top(void *ud){assert(ud==&parent_frames);parent_frames++;}
static void dispatcher_alias(void *ud){ui_menu_top(ud);}
static unsigned room_enters,room_leaves,room_ticks;
static void room_enter_test(void *ud){assert(ud==&parent_frames);room_enters++;}
static void room_leave_test(void *ud){assert(ud==&parent_frames);room_leaves++;}
static void room_tick_test(void *ud,float dt){assert(ud==&parent_frames && dt>=0);room_ticks++;}
static bool room_settled_test(void *ud){assert(ud==&parent_frames);return true;}
static void close_top(void *ud){parent_top(ud);host_menu_key=KEY_B;}
#if BB_PS1_FOLDERS
static bool reading;
static unsigned nested_waits;
#endif
static void nested_top(void *ud){
#if BB_PS1_FOLDERS
 if(reading){assert(!active && ud==&parent_frames);nested_waits++;return;}
#endif
 assert(ud==&parent_frames && active && state_ptr);settings_cached_row *rows=state_ptr->rows;
 assert(!settings_ui_run(false,ui_menu_top));assert(active && state_ptr->rows==rows);
 parent_frames++;host_menu_key=KEY_B;
}

#if BB_PS1_FOLDERS
static unsigned options_frames, earlier_frames, slot_frames, earlier_calls;
static unsigned read_tops, fallback_tops;
static void read_fallback(void *ud){assert(reading && !ud);fallback_tops++;}
static void read_present(bool game, void (*top)(void *), void (*bottom)(void *), void *ud)
{
 assert(!game && top && bottom && !host_gpu_lost);
 reading=true;
 top(ud);
 reading=false;
 bottom(ud);
}
#define ui_menu_top read_fallback
#define video_present_vsync read_present
#define r15_draw_progress_screen read_progress
static void read_progress(const char *title,const char *message,int percent,bool cancel)
{
 assert(!cancel && percent<0 && !message);
 if(!strcmp(title,"Options"))options_frames++;
 else if(!strcmp(title,Q_EARLIER_TITLE))earlier_frames++;
 else {assert(!strcmp(title,"Save slots"));slot_frames++;}
}
void bb_loading_tick(bool cancel){(void)cancel;assert(0);}
static void svcSleepThread(long long ns){(void)ns;}
#include "../../app/ui/launch_wait_ui.c"
#undef r15_draw_progress_screen
#undef video_present_vsync
#undef ui_menu_top
static bool moving, move_held;
void bb_menu_saves_hold(bool on){assert(move_held!=on);move_held=on;}
static bool open_during_move(const bb_settings_context *c)
{
 assert(move_held && c->game && !c->running && options_frames==1);
 ops_opened++;
 return !moving;
}
static int earlier_empty(const char *path)
{
 assert(move_held && earlier_frames==1 && !strcmp(path,"fixture.cue"));
 earlier_calls++;
 return 0;
}
static void check_game_page(void *ud)
{
 if(reading){assert(ud==&parent_frames);read_tops++;return;}
 assert(move_held && active && state_ptr && state_ptr->rows && state_ptr->count);
 if(moving){
  assert(state_ptr->recovery_only && !state_ptr->ops);
  for(int i=0;i<state_ptr->count;i++)
   assert(state_ptr->rows[i].row.id==APP_EARLIER);
  assert(state_ptr->rows[state_ptr->count-1].row.id==APP_EARLIER);
  if(!earlier_calls)activate(state_ptr,&state_ptr->rows[state_ptr->count-1].row,1,true);
 }else {
  assert(!state_ptr->recovery_only && state_ptr->ops && ops_read);
  build_rows(state_ptr);   /* this harness links without the shortcut editor */
  for(int i=0;i<state_ptr->count;i++)assert(strcmp(state_ptr->rows[i].row.label,"Home Menu shortcut"));
 }
 close_top(ud);
}
static void settings_move_checks(void)
{
 bb_settings_ops ops=test_ops;ops.open=open_during_move;
 const bb_shell_ops shell={.earlier_saves=earlier_empty};
 const bb_system_t sys={.id="ps1",.name="PlayStation",.settings_model=&ops,.shell=&shell};
 count_lifecycle=true;
 for(int attempt=0;attempt<2;attempt++){
  options_frames=0;
  moving=attempt==0;
  ops_opened=ops_read=ops_changed=ops_closed=parent_frames=0;
  host_menu_frames=20;confirm_step=0;
  bb_settings_game(&sys,"fixture.cue","Fixture","Fixture",check_game_page,&parent_frames);
  host_menu_frames=-1;host_menu_key=0;
  assert(parent_frames && !active && !state_ptr && !move_held);
  assert(ops_opened==1 && !ops_changed && ops_closed==attempt);
  if(moving)assert(!ops_read);
  assert(options_frames==1 && earlier_frames==1 && earlier_calls==1);
 }
 ui_menu_read_frame("Save slots",NULL,NULL);
 host_gpu_lost=true;
 ui_menu_read_frame("Save slots",NULL,NULL);
 host_gpu_lost=false;
 assert(slot_frames==1 && read_tops==3 && fallback_tops==1);
 count_lifecycle=false;
 ops_opened=ops_read=ops_changed=ops_closed=0;
}
#endif

static unsigned read_before_loss;
static bool drop_on_input;
static unsigned lifecycle_turns;
static bool settings_lifecycle(void)
{
 if(!active)return true;
 assert(++lifecycle_turns<32);
 fake_down=fake_held=0;
 if(!read_before_loss){
  assert(state_ptr && state_ptr->context.running && ops_opened==1 && ops_read);
  read_before_loss=ops_read;
 }
 host_menu_key=KEY_RIGHT;
 if(drop_on_input){
  host_gpu_lost=true;
  assert(!settings_ui_debug_key("debug-on"));
 }
 return true;
}

static bool apt_loses_rights(void)
{
 bool alive=!host_gpu_lost;
 host_gpu_lost=true;
 return alive;   /* HOME was dispatched, and the application is still alive. */
}

static void appearance_lifecycle_check(void)
{
 unsigned presented=host_present_count;
 settings_state child={0};
 settings_apt_hook=apt_loses_rights;
 appearance(&child);
 settings_apt_hook=NULL;
 assert(!child.theme_picker && host_present_count==presented && !input_without_gpu);
 host_gpu_lost=false;
}

static void settings_lifecycle_checks(void)
{
 count_lifecycle=true;
 fake_down=fake_held=0;
 host_gpu_lost=true;
 assert(!settings_ui_run(true,NULL));
 const bb_settings_context paused={.game=true,.running=true,.title="Fixture"};
 bb_settings_run(&one,&paused,NULL,NULL);
 bb_settings_game(&one,"fixture.gba","fixture","Fixture",NULL,NULL);
 assert(!active && !ops_opened);
 host_gpu_lost=false;
 platform_closing=true;
 assert(!settings_ui_run(true,NULL) && !ops_opened);
 bb_settings_run(&one,&paused,NULL,NULL);
 assert(!ops_opened);
 platform_closing=false;

 /* HOME can take the GPU while the entry's aptMainLoop is running. */
 settings_apt_hook=apt_loses_rights;
 assert(!settings_ui_run(true,NULL) && !ops_opened);
 host_gpu_lost=false;

 /* Loss before a turn must not deliver its input. Loss inside an edit
  * must not read another row. Both routes still close the model. */
 resume_requested=false;
 for(int i=0;i<2;i++) {
  ops_opened=ops_read=ops_changed=ops_closed=read_before_loss=lifecycle_turns=0;
  drop_on_input=!i;lose_gpu_on_change=i!=0;
  settings_apt_hook=settings_lifecycle;
  confirm_step=0;
  host_menu_key=0;
  assert(!settings_ui_run(true,NULL));
  assert(!active && ops_opened==1 && ops_closed==1);
  if(i)assert(ops_changed==1);
  else assert(!ops_changed);
  assert(ops_read==read_before_loss && host_gpu_lost && !input_without_gpu);
  host_gpu_lost=false;
 }
 host_menu_key=0;
 settings_apt_hook=NULL;
 platform_closing=host_gpu_lost=lose_gpu_on_change=count_lifecycle=false;
 resume_requested=true;
 puts("PASS: Settings entry, paused input, row rebuild and debug respect GPU loss and HOME Close");
}
#ifdef SHARE_TOP_TEST
// Compile the exact shared Share top/tag functions alongside real Settings/ui.c.
enum {SHARE_RELEASE,SHARE_LOCAL,SHARE_INSTALL,SHARE_CREDITS};
static const ui_destination *share_scene;static bool share_qr,serving,share_failed;
static char url[128],cia_note[160];static unsigned long served_count;
static int share_item(void){return SHARE_RELEASE;}
#define APP_NAME "BreadBox"
#define PSX3D_VERSION "1.0.0"
#include SHARE_TOP_TEST
static void share_over_settings(void *ud){
 (void)ud;const ui_destination *saved=ui_dialog_scene_set(NULL);ui_dialog_scene_set(saved);
 ui_destination share={.draw_top=ui_menu_top};share_scene=&share;
 share_test_top(NULL);share_scene=NULL;
 assert(ui_dialog_scene_set(NULL)==saved);ui_dialog_scene_set(saved);
 parent_frames++;host_menu_key=KEY_B;
}
#endif
/* The rendered card (ui_card_draw): every row, value, title and notice baseline is on a drawn ruled line; the
   selection is the highlighter's stroke (ui_mark.h) around the selected row's text, no band. */
static int ruled_rows;
static void ruled_row(int i,void *ud,ui_card_row_t *out){
 (void)ud;static const char *const l[]={"Screen","Smoothing","FPS counter","Controls","Button mappings","Rewind","Credits"};
 *out=(ui_card_row_t){.label=l[i%7],.value=i%2?"On":NULL,.icon=UI_ICON_TOGGLE,.arrows=i%2,.source=BB_SOURCE_NONE,.heading=i==3};ruled_rows++;
}
static void paper_line_checks(void)
{
 flist_t f;memset(&f,0,sizeof(f));f.hl=1;f.lift[1]=1;
 ui_card_t card={.eyebrow="SETTINGS",.eyebrow_right="2 / 5",.title="Picture",.notice="Saved for this game"};
 pause_progress=1;host_mark_n=0;host_text_begin();ui_card_draw(&f,7,1,ruled_row,NULL,&card);host_text_on=false;
 float lines[64];int nl=0;
 for(int r=0;r<host_rect_n;r++){
  host_rect_t *q=&host_rects[r];
  if(q->h==1 && ((q->w==UI_CARD_W && q->z==UI_CARD_Z_RULE) || (q->w==UI_CARD_W-2 && q->z==UI_CARD_Z_NOTICE_LINE)) && nl<64)lines[nl++]=q->y;   /* the grid, and the notice's own line */
 }
 assert(nl>=UI_CARD_ROWS+2);
 int on=0;
 for(int t=0;t<host_text_n;t++){
  float base=host_texts[t].y+host_texts[t].sy*HOST_SHEET_BASELINE;   /* the host font's own letters (both faces share its sheet) */
  bool hit=false;for(int k=0;k<nl;k++)hit|=fabsf(base-lines[k])<0.01f;
  if(!hit)fprintf(stderr,"off the lines: '%s' baseline %.2f\n",host_texts[t].s,base);
  assert(hit);on++;
 }
 assert(on>=UI_CARD_ROWS+2);   /* rows, values, the title, the eyebrow, the notice */
 for(int r=0;r<host_rect_n;r++)assert(host_rects[r].z!=UI_CARD_Z_SELECT || host_rects[r].h!=UI_CARD_ROW-1);   /* no band */
 /* one stroke, on the selected row: from left of its label to its value's arrow tip, around the text's x-height */
 assert(host_mark_n==1);ui_mark_geo *g=&host_marks[0];
 float line=UI_ROOM_CARD_ROWS_Y+2*UI_CARD_ROW-1,right=UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT;
 assert(g->variant==1 && g->n==3);
 assert(fabsf(g->x0-(UI_CARD_TEXT_X+UI_CARD_NUDGE-UI_MARK_BEFORE))<.01f && fabsf(g->x1-(right+UI_MARK_AFTER))<.01f);
 assert(g->top>=line-UI_PAPER_LINE+1 && g->bottom<=line+UI_PAPER_LINE-UI_PAPER_CAP);
 assert(g->x0>UI_CARD_MARGIN_X && g->x1<=UI_CARD_X+UI_CARD_W);
 /* a heading is never marked; nothing at all before the stroke starts drawing */
 host_mark_n=0;f.lift[3]=1;ui_card_draw(&f,7,3,ruled_row,NULL,&card);assert(host_mark_n==0);
 host_mark_n=0;f.lift[2]=0;ui_card_draw(&f,7,2,ruled_row,NULL,&card);assert(host_mark_n==1 && host_marks[0].n==0);
 /* a row without a value: the stroke ends past its label */
 host_mark_n=0;f.lift[2]=1;ui_card_draw(&f,7,2,ruled_row,NULL,&card);assert(host_mark_n==1 && host_marks[0].x1<UI_CARD_TEXT_X+UI_CARD_NUDGE+ui_text_width(NULL,UI_CARD_ROW_SIZE,"FPS counter")+UI_MARK_AFTER+.01f);
 /* Dark cards use the palette's visible selection band and a narrow focus edge. */
 for(int look=BB_LOOK_PSX3D;look<BB_LOOK_COUNT;look++) {
  theme_select_look(look);host_mark_n=0;host_text_begin();
  ui_card_draw(&f,7,2,ruled_row,NULL,&card);host_text_on=false;
  int bands=0,edges=0;
  for(int i=0;i<host_rect_n;i++) {
   const host_rect_t *r=&host_rects[i];
   if(fabsf(r->z-UI_CARD_Z_SELECT)<=UI_Z_STEP+.001f && r->h==UI_CARD_ROW) {   /* the list looks' selection (look_select) */
    assert(fabsf(r->y-(UI_CARD_ROWS_Y+2*UI_CARD_ROW))<.01f);
    bands+=r->w>UI_LOOK_FOCUS_EDGE;edges+=r->w==UI_LOOK_FOCUS_EDGE;
   }
  }
  assert(!host_mark_n && !bands && edges==1);   /* the band is the gradient (C2D_DrawRectangle), its edge solid */
 }
 theme_select_look(BB_LOOK_ROOM);
 /* the source marks: nothing for a System value, a mark for each of the others */
 for(int src=BB_SOURCE_NONE;src<=BB_SOURCE_ALL;src++){
  capture_bounds=true;ink_left=ink_top=1e9f;ink_right=ink_bottom=-1e9f;
  ui_source_mark((bb_setting_source)src,30,30,0xff000000,0xffffffff);capture_bounds=false;
  assert((ink_right>=ink_left)==(src==BB_SOURCE_CHANGED || src==BB_SOURCE_RECOMMENDED || src==BB_SOURCE_ALL));
 }
 printf("PASS: ruled card: %d texts on %d drawn lines; the selection is one highlighter stroke inside its row, none on a heading\n",on,nl);
}
/* GBA settings flicker: while a row's lift animates (about 1 s),
   every frame must draw each row's own value. Before the fix
   the label was refitted each frame and its insert into ui_fit_ex's 32-entry cache could overwrite the slot the
   value had just been read from: the value then showed another text for a frame. */
static const char *const flicker_labels[]={"Screen size","Smoothing","Color correction","Frame blend","FPS counter"};
static const char *const flicker_values[]={"Fit","Sharp","Off","On","Off"};
static void flicker_row(int i,void *ud,ui_card_row_t *out){(void)ud;*out=(ui_card_row_t){.label=flicker_labels[i],.value=flicker_values[i],.arrows=true,.source=BB_SOURCE_SYSTEM};}
/* One run: the card opens on `sel` (or moves there from `from`) and its lifts settle as ui_card_update moves them
   (1 - e^-18 dt per frame), `extra` foreign cache inserts per frame (the top screen, the bar). Returns the frames
   on which some row drew a text other than its own value, or a label changed size. */
static int flicker_run(int sel,int from,float hz,int extra)
{
 flist_t f;memset(&f,0,sizeof(f));ui_card_t card={.title="Kirby"};pause_progress=1;
 if(from>=0)f.lift[from]=1;
 float step=1-expf(-UI_MOTION_SETTLE_RATE/hz),size0[5]={0};int bad=0;char junk[32];static int serial;
 for(int frame=0;frame<(int)(1.5f*hz);frame++) {
  for(int i=0;i<5;i++)f.lift[i]+=((i==sel?1.0f:0.0f)-f.lift[i])*step;
  for(int k=0;k<extra;k++){snprintf(junk,sizeof(junk),"junk %d",serial++);ui_fit_ex(NULL,junk,.7f,.7f,100,NULL);}
  host_text_begin();ui_card_draw(&f,5,sel,flicker_row,NULL,&card);host_text_on=false;
  bool wrong=false;
  for(int i=0;i<5;i++) {
   int l=host_text_find(flicker_labels[i]),twice=0;
   for(int t=0;t<host_text_n;t++)twice+=!strcmp(host_texts[t].s,flicker_labels[i]);
   if(host_text_find(flicker_values[i])<0 || twice!=1 || l<0)wrong=true;
   else if(!frame)size0[i]=host_texts[l].sy;else if(host_texts[l].sy!=size0[i])wrong=true;
  }
  bad+=wrong;
 }
 return bad;
}
static void flicker_checks(void)
{
 int runs=0,bad=0;
 for(int hz=30;hz<=60;hz+=30)for(int sel=0;sel<5;sel++)for(int from=-1;from<5;from++)for(int extra=0;extra<4;extra++)
  if(from!=sel){bad+=flicker_run(sel,from,(float)hz,extra);runs++;}
 if(bad)fprintf(stderr,"flicker: %d frames drew a wrong value or label\n",bad);
 assert(!bad);
 printf("PASS: GBA settings flicker regression: %d runs (open on a row or move to it, 30 and 60 Hz, 0-3 other cache users per frame), every frame drew each row's own value at a steady size\n",runs);
}
/* valid UTF-8, and no "..." / U+2026 ellipsis */
static bool whole_utf8(const char *s)
{
 if(strstr(s,"...")||strstr(s,"\xe2\x80\xa6"))return false;
 for(const unsigned char *p=(const unsigned char *)s;*p;) {
  int n=*p<0x80?1:(*p&0xe0)==0xc0?2:(*p&0xf0)==0xe0?3:(*p&0xf8)==0xf0?4:0;if(!n)return false;
  for(int i=1;i<n;i++)if((p[i]&0xc0)!=0x80)return false;p+=n;
 }
 return true;
}
static void squeeze(char *out,size_t cap,const char *in){size_t n=0;for(;*in&&n+1<cap;in++)if(*in!=' ')out[n++]=*in;out[n]=0;}
/* A page on its own (no run loop): the stack holds exactly that page. */
static void page_only(settings_state *v,settings_page page,const bb_system_t *sys)
{v->depth=1;v->levels[0]=(settings_level){.page=page,.system=sys};build_rows(v);}
/* Full-value inspection: the focused row the card cuts shows its whole text on the
   top screen through the real Settings top (settings_tag) and ui_value_card, at the floor; a row that fits shows none. */
static void maximum_value_checks(void)
{
 /* PATH_LEN includes NUL. Every component is valid UTF-8 and shorter than 255 bytes. */
 char path[PATH_LEN];strcpy(path,"sdmc:/");
 for(int i=6;i<PATH_LEN-1;i++)path[i]='W';
 path[100]='/';path[200]='/';path[300]='/';path[400]='/';
 memcpy(path+20,"\xc3\xa9\xe5\x86\x92\xf0\x9f\x8d\x9e",9);path[PATH_LEN-1]=0;
 assert(strlen(path)==PATH_LEN-1 && whole_utf8(path));
 strcpy(g_cfg.games_dir,path);
 /* Keep ordinary row storage at its pre-paging budget; only one folder can be full length. */
 assert(sizeof(settings_cached_row)-sizeof(bb_settings_row)<=1600);
 static settings_cached_row cache[SETTINGS_ROWS];static settings_state v;memset(&v,0,sizeof(v));v.rows=cache;
 page_only(&v,PAGE_COLLECTION,NULL);assert(v.rows[0].row.id==APP_FOLDER);
 assert(v.rows[0].row.value==v.folder_value && !strcmp(v.rows[0].row.value,path));
 int pages=ui_value_card_pages(v.rows[0].row.label,v.rows[0].row.value);assert(pages>1);
 ui_button_t bar[UI_BAR_MAX];int nb=settings_bar(&v,bar);bool next=false;
 for(int i=0;i<nb;i++)if(bar[i].key==KEY_SELECT){assert(bar[i].icon==UI_ICON_RIGHT);next=true;}
 assert(next);
 char joined[1024]="",want[1024],got[1024];
 for(int page=0;page<pages;page++) {
  assert(v.value_page==page);host_text_begin();settings_tag(&v);host_text_on=false;
  bool cue=false,number=false;char page_number[32];snprintf(page_number,sizeof(page_number),"%d/%d",page+1,pages);
  for(int t=0;t<host_text_n;t++) {
   host_text_t *line=&host_texts[t];
   assert(whole_utf8(line->s) && line->sy*30>=UI_TEXT_FLOOR*30-0.01f);
   assert(line->y>=0 && line->y+line->sy*30<=240);
   assert(ui_text_width(NULL,line->sy,line->s)<=UI_VALUE_CARD_W-UI_VALUE_CARD_PAD*2+0.01f);
   if(!strcmp(line->s,"SEL")){cue=true;continue;}
   if(!strcmp(line->s,page_number)){number=true;continue;}
   strncat(joined,line->s,sizeof(joined)-strlen(joined)-1);
  }
  assert(cue && number);
  settings_value_input(&v,KEY_SELECT);
 }
 assert(v.value_page==0);snprintf(want,sizeof(want),"%s%s",v.rows[0].row.label,path);
 squeeze(got,sizeof(got),joined);char compact[1024];squeeze(compact,sizeof(compact),want);assert(!strcmp(compact,got));
 /* A shorter value drops the paging action; a new page starts on page one. */
 strcpy(g_cfg.games_dir,"sdmc:/games");build_rows(&v);assert(ui_value_card_pages(v.rows[0].row.label,v.rows[0].row.value)==1);
 nb=settings_bar(&v,bar);for(int i=0;i<nb;i++)assert(bar[i].key!=KEY_SELECT);
 v.value_page=pages-1;assert(push(&v,PAGE_ABOUT,NULL) && v.value_page==0);
 puts("PASS: maximum-length valid UTF-8 path: complete text reachable with SELECT, every page marked, floor/bounds kept");
}
/* Observe the real run_model after actual input frames, not calls to helpers. Settings > Systems > First system:
   row 0 is the Picture heading, row 1 the long paging row. */
static int paging_frame;
static void paging_input_top(void *unused)
{
 (void)unused;assert(active && state_ptr);settings_level *l=level(state_ptr);
 switch(paging_frame++) {
 case 0:assert(l->page==PAGE_TOP);host_menu_key=KEY_DOWN;break;                       /* Systems */
 case 1:assert(l->selected==1);host_menu_key=KEY_A;break;
 case 2:assert(l->page==PAGE_SYSTEMS && l->selected==0);host_menu_key=KEY_A;break;      /* First system */
 case 3:assert(l->page==PAGE_SYSTEM && l->system==&one && l->selected==1 && state_ptr->value_page==0);
  assert(ui_value_card_pages(state_ptr->rows[1].row.label,state_ptr->rows[1].row.value)>1);host_menu_key=KEY_SELECT;break;
 case 4:assert(state_ptr->value_page==1);host_menu_key=KEY_DOWN;break;
 case 5:assert(l->selected==2 && state_ptr->value_page==0);host_menu_key=KEY_UP;break;
 case 6:assert(l->selected==1 && state_ptr->value_page==0);host_menu_key=KEY_UP;break;        /* the heading above: the press wraps to the last row */
 case 7:assert(l->selected==state_ptr->count-1);l->selected=1;host_menu_key=KEY_SELECT;break;   /* Up past the first row wraps to the last (the heading is passed); back to row 1 */
 case 8:assert(state_ptr->value_page==1);host_menu_key=KEY_RIGHT;break;
 case 9:assert(changed==1 && state_ptr->value_page==0 && !strcmp(state_ptr->rows[1].row.value,"Changed"));host_menu_key=KEY_R;break;
 case 10:assert(!strcmp(state_ptr->rows[l->selected].row.label,"Shared shortcut") || !strcmp(state_ptr->rows[l->selected].row.label,"Equal but overridden"));
  assert(state_ptr->rows[l->selected-1].row.kind==BB_ROW_HEADING);host_menu_key=KEY_B;break;   /* R: Controls' first row */
 case 11:assert(l->page==PAGE_SYSTEMS && l->selected==0);host_menu_key=KEY_B;break;
 case 12:assert(l->page==PAGE_TOP && l->selected==1);host_menu_key=KEY_B;break;          /* B at the top: Settings closes */
 default:assert(!"unexpected Settings frame");
 }
}
static void paging_reset_input_checks(void)
{
 memset(paging_label,'W',sizeof(paging_label)-1);paging_label[sizeof(paging_label)-1]=0;
 memset(paging_value,'W',sizeof(paging_value)-1);paging_value[sizeof(paging_value)-1]=0;
 paging_inputs=true;paging_frame=0;changed=0;resume_requested=false;
 host_render_top=true;host_menu_key=0;host_menu_frames=100;confirm_step=0;
 bb_settings_context context={0};assert(!run_model(NULL,&context,paging_input_top,NULL,NULL));
 assert(paging_frame==13 && !active);host_menu_frames=-1;host_menu_key=0;paging_inputs=false;resume_requested=true;
 puts("PASS: real Settings frames: top > Systems > system (A, A), SELECT paging, DOWN/UP (no stop on a heading), RIGHT change, R heading jump, B back each level and out");
}
static void value_inspection_checks(void)
{
 static const char *const labels[]={"Games folder","FF keys","Folder"};
 static const char *const values[]={"sdmc:/roms/Spiele und Sammlungen/BreadBox_Sammlung_2026/PlayStation-Ordner-mit-einem-langen-Namen",
  "SELECT + ZL + ZR + L + R + Y + X",
  "\xe3\x82\xb2\xe3\x83\xbc\xe3\x83\xa0\xe3\x83\x95\xe3\x82\xa9\xe3\x83\xab\xe3\x83\x80 \xc3\x9c" "bersicht der Sammlung f\xc3\xbcr BreadBox und PlayStation \xe2\x80\x94 Gro\xc3\x9f" "e Ordner"};
 static settings_cached_row rows[1];
 static settings_state v;memset(&v,0,sizeof(v));v.rows=rows;v.count=1;v.depth=1;v.levels[0].page=PAGE_COLLECTION;
 for(int i=0;i<3;i++) {
  rows[0].row=(bb_settings_row){.id=0,.label=labels[i],.value=values[i],.kind=BB_ROW_VALUE};
  ui_card_row_t r;card_row(0,&v,&r);assert(ui_card_row_cut(&r));   /* the bottom card shows it cut */
  host_text_begin();settings_tag(&v);host_text_on=false;
  assert(host_text_n>=2);
  char joined[1024]="",want[1024],got[1024];
  for(int t=0;t<host_text_n;t++) {
   assert(!host_texts[t].font && host_texts[t].sy*30>=UI_TEXT_FLOOR*30-0.01f && whole_utf8(host_texts[t].s));
   assert(ui_text_width(NULL,host_texts[t].sy,host_texts[t].s)<=UI_VALUE_CARD_W-UI_VALUE_CARD_PAD*2+0.01f);
   strncat(joined,host_texts[t].s,sizeof(joined)-strlen(joined)-1);
  }
  char full[512];snprintf(full,sizeof(full),"%s%s",labels[i],values[i]);
  squeeze(want,sizeof(want),full);squeeze(got,sizeof(got),joined);assert(!strcmp(want,got));
 }
 static const struct {const char *value,*desc_key;} firmware[]={
  {"PlayStation BIOS (Europe, 2.2) Rev. 12","ps1.bios"},
  {"Game Boy Advance BIOS","gba.bios"},
 };
 for(unsigned i=0;i<sizeof(firmware)/sizeof(*firmware);i++) {
  rows[0].row=(bb_settings_row){.label="BIOS",.value=firmware[i].value,.desc_key=firmware[i].desc_key,
   .kind=BB_ROW_VALUE,.describe_long_value=true};
  ui_card_row_t bios;card_row(0,&v,&bios);assert(ui_card_row_cut(&bios));
  host_text_begin();settings_tag(&v);host_text_on=false;
  int name=0;char help[128]="";
  for(int t=0;t<host_text_n;t++){
   if(!strcmp(host_texts[t].s,firmware[i].value))name++;
   else strncat(help,host_texts[t].s,sizeof(help)-strlen(help)-1);
  }
  char expected_help[128],actual_help[128];
  squeeze(expected_help,sizeof(expected_help),"Uses this BIOS file when you start over.");
  squeeze(actual_help,sizeof(actual_help),help);
  assert(name==1 && !strcmp(expected_help,actual_help));
 }
 rows[0].row=(bb_settings_row){.id=0,.label="Smoothing",.value="On",.kind=BB_ROW_VALUE};
 ui_card_row_t r;card_row(0,&v,&r);assert(!ui_card_row_cut(&r));
 host_text_begin();settings_tag(&v);host_text_on=false;assert(host_text_n==0);   /* no chatter for a whole row */
/* A value that costs speed: its words, on the consoles it costs on only; its description above is unchanged. */
 for(int newer=0;newer<2;newer++){
  g_new3ds=newer;
  rows[0].row=(bb_settings_row){.id=0,.label="Rewind",.value="On",.desc_key="ps1.rewind",.kind=BB_ROW_VALUE};
  v.desc_note=1;host_text_begin();settings_tag(&v);host_text_on=false;
  int note=0,body=0;for(int t=0;t<host_text_n;t++){note+=!strcmp(host_texts[t].s,"A tiny hitch about once a second.");body+=!!strstr(host_texts[t].s,"Hold Rewind");}
  assert(note==newer && body>0);
  rows[0].row.value="Off";host_text_begin();settings_tag(&v);host_text_on=false;   /* no cost: no note */
  for(int t=0;t<host_text_n;t++)assert(!strstr(host_texts[t].s,"slower"));
 }
 g_new3ds=1;v.desc_note=0;
 puts("PASS: focused cut rows (long folder, key combo, multibyte) shown whole on the top screen at the floor");
}
/* One paper for every page: the sheet's paper darkens toward its lower left over the card window, the same on a short page
   and a long one, at the top of a scrolled list and at its end. The drawn paper's first corner is the theme's paper and its
   last corner is that paper mixed toward the edge by the drawn height over the window (UI_CARD_H), never by the sheet's. */
static void paper_same_everywhere_checks(void)
{
 paper_t p;paper_get(&p);
 const int rows[]={1,3,5,7,9,12,20,40};int pages=0;
 for(unsigned r=0;r<sizeof(rows)/sizeof(rows[0]);r++)
  for(int where=0;where<3;where++){
   const int n=rows[r];flist_t f;memset(&f,0,sizeof(f));f.hl=1;
   int sel=where==0?0:where==1?n/2:n-1;f.scroll=where==0?0:where==1?(n>UI_CARD_ROWS?(n-UI_CARD_ROWS)/2.0f:0):(n>UI_CARD_ROWS?(float)(n-UI_CARD_ROWS):0);
   ui_card_t card={.title="Advanced"};
   pause_progress=1;host_text_begin();ui_card_draw(&f,n,sel,ruled_row,NULL,&card);host_text_on=false;
   int found=0;
   for(int g=0;g<host_grad_n;g++){
    host_grad_t *q=&host_grads[g];if(q->z!=UI_CARD_Z_PAPER)continue;found++;
    assert((q->top_left&0xffffff)==(p.paper&0xffffff));
    if(q->h>BAR_TOP-UI_CARD_Y+.5f){fprintf(stderr,"the paper gradient is stretched over the sheet: %d rows draw it %.0f px tall (the card window is %d)\n",n,q->h,BAR_TOP-UI_CARD_Y);assert(0);}
    const float t=fminf(q->h/(float)UI_CARD_H,1.0f);
    for(int shift=0;shift<24;shift+=8){
     const float from=(p.paper>>shift)&255,to=(p.edge>>shift)&255,got=(q->bottom_left>>shift)&255;
     if(fabsf(got-(from+(to-from)*t))>1.5f){fprintf(stderr,"paper differs: %d rows, scroll %.1f, drawn height %.0f, channel %d: %.0f, want %.1f\n",n,f.scroll,q->h,shift/8,got,from+(to-from)*t);assert(0);}
    }
   }
   assert(found==1);pages++;
  }
 printf("PASS: one paper on every page: %d pages (1-40 rows, top, middle and end of the list) draw the same paper over the card window\n",pages);
}
/* A description is wrapped once: a frame that draws the box again (or asks how many lines it takes) measures nothing, whatever
   else evicted the width cache between frames; and the raise the box asks of the scene reads back and resets. */
static void depth_overlay(void *unused)
{
 (void)unused;
 ui_desc_t empty={.lines=2},text={.text="Shows the game at its own size."};
 ui_desc_box(&empty);assert(!host_depth_on);   /* a card drawn after the box in the overlay is still above the scene */
 ui_desc_box(&text);assert(!host_depth_on);
}
static void desc_frame_cost_checks(void)
{
 const char *text="Shows the game at its own size, with the original borders.";
 ui_desc_t d={.text=text,.type="Tested"};
 host_text_begin();ui_desc_box(&d);host_text_on=false;   /* the first frame lays the words out */
 if(!(ui_desc_fits(text) && ui_desc_lines(text)>=1))fprintf(stderr,"fits %d lines %d\n",ui_desc_fits(text),ui_desc_lines(text));
 assert(ui_desc_fits(text) && ui_desc_lines(text)>=1);
 for(int frame=0;frame<6;frame++){
  for(int e=0;e<40;e++){char junk[24];snprintf(junk,sizeof(junk),"evict %d %d",frame,e);ui_text_width(NULL,.5f,junk);}
  const int before=host_measures;
  host_text_begin();ui_desc_box(&d);host_text_on=false;
  const bool fits=ui_desc_fits(text);const int lines=ui_desc_lines(text);(void)fits;(void)lines;
  if(host_measures!=before)fprintf(stderr,"the description box measured %d times on a steady frame\n",host_measures-before);
  assert(host_measures==before);
 }
 ui_top_raise(24);assert(ui_top_raised()==24);ui_top_raise(0);assert(ui_top_raised()==0);
 /* the box leaves the depth test as it found it: on after a plain draw, off for what an overlay draws after it */
 host_depth_on=true;ui_desc_t empty={.lines=2};ui_desc_box(&empty);assert(host_depth_on);
 host_depth_on=true;ui_desc_box(&d);assert(host_depth_on);
 ui_destination_draw_top(NULL,depth_overlay,NULL);assert(host_depth_on);
 printf("PASS: a description is laid out once: steady frames measure nothing; the scene raise reads back\n");
}
/* The description table: every text fits the box (a value's own line in two lines), no key is empty or doubled, and each
   value's line is under a key that has its own general line (so a missing value text falls back to something). */
static void text_table_checks(void)
{
 static char key[512][96],text[512][320];int n=0;
 FILE *f=fopen("romfs:/text/en.txt","rb");assert(f);
 char line[512];
 while(fgets(line,sizeof(line),f)){
  line[strcspn(line,"\r\n")]=0;if(!*line || *line=='#')continue;
  char *eq=strchr(line,'=');assert(eq && eq>line && eq[1]);*eq=0;
  assert(n<512 && strlen(line)<sizeof(key[0]) && strlen(eq+1)<sizeof(text[0]));
  for(int i=0;i<n;i++)assert(strcmp(key[i],line));   /* no key twice */
  snprintf(key[n],sizeof(key[n]),"%s",line);snprintf(text[n],sizeof(text[n]),"%s",eq+1);n++;
 }
 fclose(f);
 /* no key (or an empty one) names nothing: no crash, no match */
 {int cursor=0;assert(bb_text_open());
  assert(!bb_text_cost_any(NULL,false) && !bb_text_cost_any("",true));
  assert(!bb_text_each(NULL,&cursor) && !bb_text_each("",&cursor) && !bb_text_each("gba.screen_size",NULL));
  assert(!bb_text(NULL) && !bb_text_value(NULL,"on") && bb_text_cost(NULL,NULL,false,NULL)==0);
  bb_text_close();}
 for(int i=0;i<n;i++){
  bool value=false;   /* a value's line: some other key is this key minus its last .name */
  const char *dot=strrchr(key[i],'.');
  if(dot && !strncmp(dot,".cost",5)) {   /* a cost entry: the class from the allowed set, words that fit the note line, a major with its reason */
   char base[96];snprintf(base,sizeof(base),"%.*s",(int)(dot-key[i]),key[i]);
   if(!strcmp(dot,".cost_text")){assert(ui_desc_lines(text[i])==1 && ui_desc_fits(text[i]));continue;}
   assert(!strcmp(dot,".cost") || !strcmp(dot,".cost_old") || !strcmp(dot,".cost_new"));
   assert(!strcmp(text[i],"none") || !strcmp(text[i],"minor") || !strcmp(text[i],"major"));
   bool has_value=false;for(int j=0;j<n;j++)has_value|=!strcmp(key[j],base);assert(has_value);   /* costs belong to a value that has its line */
   if(!strcmp(text[i],"major")){char want[112];snprintf(want,sizeof(want),"%s.cost_text",base);bool reason=false;for(int j=0;j<n;j++)reason|=!strcmp(key[j],want);assert(reason);}
   continue;
  }
  if(!strcmp(key[i],"cost.minor") || !strcmp(key[i],"cost.major")){assert(ui_desc_lines(text[i])==1);continue;}
  /* A label is a word on a row or button, not a description: one short line, no full stop. */
  if(!strncmp(key[i],"label.",6)){assert(ui_desc_lines(text[i])==1 && strlen(text[i])<=16 && !strchr(text[i],'.') && !strcmp(bb_text(key[i]),text[i]));continue;}
  if(dot){char base[96];snprintf(base,sizeof(base),"%.*s",(int)(dot-key[i]),key[i]);for(int j=0;j<n;j++)value|=!strcmp(key[j],base);}
  if(!ui_desc_fits(text[i]) || (value && ui_desc_lines(text[i])>2) || !strchr(text[i],'.') || strstr(text[i],"...")){fprintf(stderr,"text does not fit its box: %s\n",key[i]);assert(0);}
  assert(!strcmp(bb_text(key[i]),text[i]));
 }
 for(int i=0;i<n;i++){const char *dot=strrchr(key[i],'.');if(!dot || !strncmp(dot,".cost",5) || !strncmp(key[i],"cost.",5))continue;   /* a value's text is not the general text */
  char base[96];snprintf(base,sizeof(base),"%.*s",(int)(dot-key[i]),key[i]);const char *g=bb_text(base);if(g)assert(strcmp(g,text[i]));}
 assert(!bb_text("no.such.key") && !bb_text_value("no.such.key","x"));   /* a missing key is NULL, not a crash */
 printf("PASS: description table: %d texts, each fits its box, values' lines in two lines\n",n);
}
/* The room bar: only the chosen place's tab carries the A glyph. */
static void room_cue_checks(void)
{
 for(int lit=0;lit<4;lit++) {
  ui_button_t b[4]={{0,"Shelf",UI_ICON_TOGGLE,false},{0,"Settings",UI_ICON_TOGGLE,false},{0,"Share",UI_ICON_TOGGLE,false},{0,"Quit",UI_ICON_EXIT,false}};
  b[lit].key=KEY_A;
  host_text_begin();ui_tabs_icons(b,4,lit);host_text_on=false;
  int a=-1,count=0;for(int t=0;t<host_text_n;t++)if(!strcmp(host_texts[t].s,"\xee\x80\x80")){a=t;count++;}
  assert(count==1 && host_texts[a].x>=lit*80 && host_texts[a].x<(lit+1)*80);
  for(int t=0;t<host_text_n;t++)assert(strcmp(host_texts[t].s,"Shelf")&&strcmp(host_texts[t].s,"Quit"));
 }
 puts("PASS: room bar: the A glyph only on the chosen place, no captions");
}
static int count_id(const settings_state *s,int id){int n=0;for(int i=0;i<s->count;i++)n+=s->rows[i].row.id==id;return n;}
static int find_label(const settings_state *s,const char *label){for(int i=0;i<s->count;i++)if(!strcmp(s->rows[i].row.label,label))return i;return -1;}
/* Every row's label and value fit the card at real metrics (the system font's stand-in), as the focused row draws it. */
static void fit_checks(settings_state *s,bool scrolls)
{
 for(int i=0;i<s->count;i++){ui_card_row_t r;card_row(i,s,&r);if(r.heading)continue;
  if(ui_card_row_cut(&r))fprintf(stderr,"cut: page %d '%s' '%s'\n",level(s)->page,r.label,r.value?r.value:"");
  assert(!ui_card_row_cut(&r));}
 if(!scrolls)assert(s->count<=UI_CARD_ROWS);
}
/* Every row of a page for tests/settings_b/fit.py (the Azahar-calibrated width model): label, value, arrows. */
static void fit_dump(settings_state *s,int newer)
{
 for(int i=0;i<s->count;i++){ui_card_row_t r;card_row(i,s,&r);if(r.heading)continue;
  char sentence[128];const char *d=row_tag_text(&s->rows[i].row,sentence,sizeof(sentence));   /* the top screen's description */
  if(!d && !s->rows[i].row.no_description)fprintf(stderr,"no description: page %d '%s'\n",level(s)->page,r.label);
  assert(((d && *d) || s->rows[i].row.no_description) && (!d || strcmp(d,r.label)));
  printf("FITROW\t%d\t%d\t%s\t%s\t%d\n",newer,level(s)->page,r.label,r.value?r.value:"",r.arrows);}
}
/* The tree, page by page (Old and New): what each page holds, nothing doubled, Y only where a scope is, fits. */
static void tree_checks(void)
{
 static settings_cached_row cache[SETTINGS_ROWS];
 for(int newer=0;newer<2;newer++) {
  g_new3ds=newer;room_show_hands=false;
  static settings_state s;memset(&s,0,sizeof(s));s.rows=cache;
  assert(push(&s,PAGE_TOP,NULL) && s.count==5);fit_dump(&s,newer);
  static const char *const top[]={"Customize","Systems","Collection","Updates","About"};
  for(int i=0;i<5;i++)assert(!strcmp(s.rows[i].row.label,top[i]) && !strcmp(s.rows[i].row.value,">"));
  fit_checks(&s,false);assert(!reset_scope(&s));
  /* Customize: Theme; the shared shortcuts once (Rewind keys and the button side on the New only); rail prefs */
  assert(push(&s,PAGE_CUSTOMIZE,NULL));fit_checks(&s,true);assert(reset_scope(&s));
  assert(count_id(&s,APP_THEME)==1 && count_id(&s,APP_HOTKEY)==1 && count_id(&s,APP_HOTKEY+1)==newer && count_id(&s,APP_SIDE)==1 && count_id(&s,APP_RAIL_LABELS)==1 && count_id(&s,APP_PAPER)==1 && count_id(&s,APP_BTN_STYLE)==1 && count_id(&s,APP_ICONS)==1 && count_id(&s,APP_UI_FONT)==1 && count_id(&s,APP_AUTO_DIM)==1 && count_id(&s,APP_AUDIO_BOOST)==1 && count_id(&s,APP_HANDS)==0);
  for(int i=0;i<s.count;i++)printf("CUSTOMIZE\t%d\t%s\n",newer,s.rows[i].row.label);
  fit_dump(&s,newer);
  room_show_hands=true;build_rows(&s);assert(count_id(&s,APP_HANDS)==1);assert(push(&s,PAGE_HANDS,NULL) && s.count==2 && settings_ui_hands_row());fit_dump(&s,newer);
  assert(pop(&s) && !settings_ui_hands_row());room_show_hands=false;assert(pop(&s));
  /* Systems: each registered system with settings, from the registry (a new one appears by itself) */
  assert(push(&s,PAGE_SYSTEMS,NULL) && s.count==2 && count_id(&s,APP_SYSTEM)==1 && count_id(&s,APP_SYSTEM+1)==1 && count_id(&s,APP_SYSTEM+2)==0);
  fit_checks(&s,false);assert(!reset_scope(&s));
  /* a system: headings, its main rows, More: Advanced (no Help row: a setting is explained by its description); the Advanced rows only on the Advanced page */
  assert(push(&s,PAGE_SYSTEM,&one) && s.ops==&test_ops);assert(reset_scope(&s));
  static const char *const want[]={"Picture","Inherited","Tested","Controls","Equal but overridden","Shared shortcut","More","Advanced"};
  assert(s.count==8);for(int i=0;i<8;i++)assert(!strcmp(s.rows[i].row.label,want[i]));
  assert(s.rows[0].row.kind==BB_ROW_HEADING && s.rows[6].row.kind==BB_ROW_HEADING && level(&s)->selected==1);
  assert(find_label(&s,"Frameskip")<0 && !strcmp(page_title(&s),"First system"));
  {bool again=false;int depth=s.depth,at=level(&s)->selected;   /* START opens nothing: no help pager */
   settings_act(&s,KEY_START,NULL,&again);assert(s.depth==depth && level(&s)->selected==at);}
  assert(push(&s,PAGE_ADVANCED,NULL) && level(&s)->system==&one && s.ops==&test_ops && reset_scope(&s));
  assert(find_label(&s,"Frameskip")>=0 && find_label(&s,"CPU speed")>=0 && find_label(&s,"Inherited")<0 && find_label(&s,"Help")<0 && count_id(&s,APP_ADVANCED)==0);
  assert(!strcmp(page_title(&s),"Advanced"));
  assert(pop(&s) && s.ops==&test_ops && pop(&s) && !s.ops);   /* the model closes when its pages are left */
  assert(pop(&s));
  assert(push(&s,PAGE_COLLECTION,NULL) && s.count==3 && count_id(&s,APP_FOLDER)==1 && count_id(&s,APP_IMPORT)==1 && count_id(&s,APP_BACKGROUND_WORK)==1);fit_dump(&s,newer);fit_checks(&s,false);assert(!reset_scope(&s));assert(pop(&s));
  assert(push(&s,PAGE_ABOUT,NULL) && count_id(&s,APP_CREDITS)==1 && count_id(&s,APP_INSTALL)==1 && count_id(&s,APP_WELCOME)==1);fit_dump(&s,newer);fit_checks(&s,false);
  bb_settings_row *w=&s.rows[find_label(&s,"Welcome")].row;welcome_opened=0;activate(&s,w,1,true);assert(welcome_opened==1 && !settings_ui_take_folders());
  /* X on the tour's games card: Settings closes for the games-folder picker, as the Games folder row does */
  welcome_x=true;activate(&s,w,1,true);assert(welcome_opened==2 && settings_ui_take_folders() && !settings_ui_take_folders());welcome_x=false;
  assert(pop(&s) && !pop(&s));   /* B at the top leaves */
  /* no tab bar, Sections, Source marks or reset rows anywhere */
  for(int p=0;p<PAGE_COUNT;p++)assert(!page_titles[p] || (strcmp(page_titles[p],"Sections") && strcmp(page_titles[p],"Source marks")));
 }
 /* the oscilloscope's path fits the glass at the context floor, for the real systems and sections (the host font
    is wider than the 3DS's): the full names, or the short ones where the full do not fit */
 static const bb_system_t ps={.name="PlayStation",.short_name="PS1"},gb={.name="Game Boy Advance",.short_name="GBA"};
 static const char *const sections[]={"Picture","Controls","Saves","Cartridge","Cheats","Speed","Compatibility","Troubleshooting"};
 int shortened=0;
 for(int sys=0;sys<2;sys++)for(unsigned i=0;i<sizeof(sections)/sizeof(*sections);i++){
  static settings_state ss;memset(&ss,0,sizeof(ss));ss.rows=cache;ss.depth=1;ss.levels[0]=(settings_level){.page=PAGE_SYSTEM,.system=sys?&gb:&ps};
  ss.count=1;ss.rows[0].row=(bb_settings_row){.label="Row",.section=sections[i]};
  const char *path=settings_path_fit(&ss,UI_SETTINGS_SCOPE_MAX_W);
  if(ui_text_width(NULL,UI_FONT_CONTEXT,path)>UI_SETTINGS_SCOPE_MAX_W)fprintf(stderr,"scope path too wide: %s\n",path);
  assert(ui_text_width(NULL,UI_FONT_CONTEXT,path)<=UI_SETTINGS_SCOPE_MAX_W && strstr(path,sections[i]));
  shortened+=strncmp(path,sys?"Game":"Play",4)!=0;
 }
 printf("scope paths: %d of 16 use the short system name on the host font\n",shortened);
 g_new3ds=false;
 puts("PASS: settings tree (Old, New): top list of 5 (no scroll), Customize with the shared shortcuts once, Systems from the registry, a system's sectioned list + Advanced + Help, Collection, About + Welcome; Y only on a scope; every label fits");
}
/* B goes up one level and a page reopens on the row it was left on; L / R jump between headings without wrapping. */
static void navigation_checks(void)
{
 static settings_cached_row cache[SETTINGS_ROWS];static settings_state s;memset(&s,0,sizeof(s));s.rows=cache;
 assert(push(&s,PAGE_TOP,NULL));level(&s)->selected=1;
 assert(push(&s,PAGE_SYSTEMS,NULL));level(&s)->selected=1;
 assert(push(&s,PAGE_SYSTEM,&two) && level(&s)->selected==1);
 assert(heading_jump(&s,1) && level(&s)->selected==4);     /* Controls' first row */
 assert(heading_jump(&s,1) && level(&s)->selected==7);     /* More: Advanced */
 assert(!heading_jump(&s,1) && level(&s)->selected==7);    /* the last heading: no wrap */
 assert(heading_jump(&s,-1) && level(&s)->selected==4);
 level(&s)->selected=5;assert(heading_jump(&s,-1) && level(&s)->selected==4);   /* L inside a section: its first row */
 assert(heading_jump(&s,-1) && level(&s)->selected==1 && !heading_jump(&s,-1));
 level(&s)->selected=5;
 assert(pop(&s) && level(&s)->page==PAGE_SYSTEMS && level(&s)->selected==1);
 assert(push(&s,PAGE_SYSTEM,&two) && level(&s)->selected==5);   /* remembered per system */
 assert(pop(&s) && push(&s,PAGE_SYSTEM,&one) && level(&s)->selected==1);   /* the other system: its own memory */
 assert(pop(&s) && pop(&s) && level(&s)->page==PAGE_TOP && level(&s)->selected==1 && !pop(&s));
 system_open(&s,NULL);
 /* a game's own Settings: the system page is the root, titled with the game; B leaves */
 memset(&s,0,sizeof(s));s.rows=cache;s.context=(bb_settings_context){.game=true,.key="k",.title="Crash Bandicoot (USA).cue"};
 ui_clean_title(s.context.title,s.title,sizeof(s.title));   /* as run_model does: the library's name */
 assert(push(&s,PAGE_SYSTEM,&one) && opened && s.depth==1 && !strcmp(page_title(&s),"Crash Bandicoot") && !pop(&s));
 assert(push(&s,PAGE_ADVANCED,NULL) && !strcmp(page_title(&s),"Advanced") && pop(&s) && s.depth==1);
 s.ops->clear(2);assert(cleared==2);s.ops->reset(BB_RESET_CONTROLS);assert(resets==BB_RESET_CONTROLS+1);
 system_open(&s,NULL);
 puts("PASS: navigation: B up one level, rows remembered per page and per system, L/R heading jumps stop at the ends, a game's list is the root");
}
/* The 10 most-used settings: presses from "Settings just opened in the room" (Collection's row is the third). */
static void press_counts(void)
{
 /* top: Customize 0, Systems 1, Collection 2, Updates 3, About 4. PlayStation is the first system, GBA the second;
    on PS1's list Picture's Screen is row 1, Smoothing 2, FPS counter 3; Controls heading 5, Button mappings 6;
    on GBA's Screen size 1, Color correction 3. Customize: Theme 0, FF keys 1. */
 static const struct {const char *what;int presses;const char *how;} table[]={
  {"Theme Room (Day)->Room (Night)",3,"A, Down, Right"},{"PS1 Screen",4,"Down, A, A, Right"},{"PS1 Smoothing",5,"Down, A, A, Down, Right"},
  {"PS1 FPS counter",6,"Down, A, A, Down, Down, Right"},{"GBA Screen size",5,"Down, A, Down, A, Right"},
  {"GBA Color correction",7,"Down, A, Down, A, Down, Down, Right"},{"PS1 Button mappings (open)",5,"Down, A, A, R, A"},
  {"Games folder (open)",4,"Down, Down, A, A"},{"Updates page (open)",4,"Down x3, A"},{"FF keys",4,"A, Down, Down, Right"}};
 int total=0;for(unsigned i=0;i<sizeof(table)/sizeof(*table);i++){printf("PRESSES\t%s\t%d\t%s\n",table[i].what,table[i].presses,table[i].how);total+=table[i].presses;}
 printf("PRESSES\ttotal\t%d\n",total);
}
/* Customize > Icons and Font: Theme, the built-ins, then what the player dropped on the SD card; Left and Right wrap both
 * ways, X clears to Theme, and a name nobody gave a description gets the generic one. */
static int test_sd_fonts,test_sd_icons;
int theme_pack_sd_font_count(void){return test_sd_fonts;}
const char *theme_pack_sd_font_name(int i){static const char *const n[]={"alpha","My Font"};return i>=0&&i<test_sd_fonts?n[i]:NULL;}
int theme_pack_sd_icons_count(void){return test_sd_icons;}
const char *theme_pack_sd_icons_name(int i){static const char *const n[]={"Pack-1"};return i>=0&&i<test_sd_icons?n[i]:NULL;}
static void icons_font_checks(void)
{
 static settings_state s;static settings_cached_row cache[SETTINGS_ROWS];
 s.rows=cache;
 assert(push(&s,PAGE_TOP,NULL) && push(&s,PAGE_CUSTOMIZE,NULL));
 int icons=find_label(&s,"Icons"),font=find_label(&s,"Font");
 assert(icons>0 && font==icons+1 && find_label(&s,"Button style")==icons-1 && find_label(&s,"Auto-dim bottom")==font+1);
 for(int pass=0;pass<2;pass++) {
  bool is_font=pass;int row=is_font?font:icons;
  static const char *const font_values[]={"Theme","Handwritten","Clean","Classic","Mono","Pixel","Rounded","alpha","My Font"};
  static const char *const icon_values[]={"Theme","Hand-drawn","Clean","Pack-1"};
  const char *const *values=is_font?font_values:icon_values;
  test_sd_fonts=is_font?2:0;test_sd_icons=is_font?0:1;
  int n=is_font?9:4;
  config_customize_defaults();config_ui_font_set_id("");config_icon_pack_set_id("");build_rows(&s);
  assert(!strcmp(s.rows[row].row.value,"Theme"));
  for(int step=1;step<=n;step++) {                   /* Right goes through every choice and wraps to Theme */
   bb_settings_row r=s.rows[row].row;assert(activate(&s,&r,1,false));build_rows(&s);
   assert(!strcmp(s.rows[row].row.value,values[step%n]));
   assert(!strcmp(s.rows[row].row.desc_key,step%n>=n-(is_font?2:1)?(is_font?"app.font.custom":"app.icons.custom"):(is_font?"app.font":"app.icons")));
   const char *id=is_font?config_ui_font_id():config_icon_pack_id();
   assert(step%n?*id:!*id);
  }
  {bb_settings_row r=s.rows[row].row;assert(activate(&s,&r,-1,false));build_rows(&s);assert(!strcmp(s.rows[row].row.value,values[n-1]));}   /* Left from Theme wraps to the last */
  {bb_settings_row r=s.rows[row].row;assert(activate(&s,&r,-1,false));build_rows(&s);assert(!strcmp(s.rows[row].row.value,values[n-2]));}
  {bb_settings_row r=s.rows[row].row;assert(activate(&s,&r,1,false));build_rows(&s);assert(!strcmp(s.rows[row].row.value,values[n-1]));}      /* Right goes forward (A opens the picker: its own test) */
  {bb_settings_row r=s.rows[row].row;clear_row(&s,&r);build_rows(&s);assert(!strcmp(s.rows[row].row.value,"Theme"));}                      /* X: Theme */
  /* a drop-in taken off the card since it was chosen reads as Theme, and the saved id stays until the player changes it */
  if(is_font)config_ui_font_set_id("sd:ghost");else config_icon_pack_set_id("sd:ghost");
  build_rows(&s);assert(!strcmp(s.rows[row].row.value,"Theme"));
  {bb_settings_row r=s.rows[row].row;assert(activate(&s,&r,1,false));build_rows(&s);assert(!strcmp(s.rows[row].row.value,values[1]));}
 }
 test_sd_fonts=test_sd_icons=0;
 config_customize_defaults();                          /* the Customize reset sets both back to Theme */
 config_ui_font_set_id("mono");config_icon_pack_set_id("clean");config_customize_defaults();
 build_rows(&s);assert(!config_ui_font_id()[0] && !config_icon_pack_id()[0]);
 assert(pop(&s));
 puts("PASS: Customize Icons and Font cycle Theme, the built-ins and the SD drop-ins both ways, clear to Theme and survive a missing file");
}
/* The value picker: a row of 4 or more choices opens a card on A ("Open", the chevron icon); 2-3 choices change in place
 * ("Change", the arrows icon). Paper, Font, Icons and the hands preview as you scroll, B puts the saved choice back and
 * A keeps it; a system row of 4 or more names its choices and A steps the setting to the chosen one. */
static const u32 *pick_script;static unsigned pick_at,pick_end;static int pick_log[64],pick_logged;static int (*pick_probe)(void);
static bool pick_apt(void)
{
 if(pick_at>pick_end+64)return false;   /* a picker that never ended */
 if(pick_probe && pick_logged<64)pick_log[pick_logged++]=pick_probe();
 fake_down=fake_held=pick_at<pick_end?pick_script[pick_at]:0;pick_at++;
 return true;
}
static bool pick_saw(int v){for(int i=0;i<pick_logged;i++)if(pick_log[i]==v)return true;return false;}
#define PICK(probe,...) do{static const u32 keys_[]={__VA_ARGS__};pick_script=keys_;pick_end=sizeof(keys_)/sizeof(*keys_);pick_at=0;pick_logged=0;pick_probe=probe;}while(0)
static void pick_open(settings_state *s,const char *label)
{
 bb_settings_row r=s->rows[find_label(s,label)].row;
 settings_apt_hook=pick_apt;
 assert(activate(s,&r,1,true)==false);   /* a picker is not an in-place change */
 settings_apt_hook=NULL;fake_down=fake_held=0;if(pick_at>pick_end+4)fprintf(stderr,"picker %s never ended (%u of %u keys)\n",label,pick_at,pick_end);assert(pick_at<=pick_end+4);   /* the loop ended on its own key (a few frames of turn checks after it) */
 build_rows(s);
}
static int paper_probe(void){return config_paper_style();}
static int skin_probe(void){return g_cfg.hand_skin;}
static const char *a_button(settings_state *s,const char *label,int *icon)
{
 level(s)->selected=find_label(s,label);assert(level(s)->selected>=0);
 ui_button_t bar[UI_BAR_MAX];int n=settings_bar(s,bar);
 for(int i=0;i<n;i++)if(bar[i].key==KEY_A){*icon=bar[i].icon;return bar[i].label;}
 assert(0);return NULL;
}
static int picky_v,picky_changes,desc_v;
static const char *const picky_names[]={"Off","Low","Mid","High","Max"};
static int applied;
static void apply_many(int value){applied=value;}
static void many_choices(bb_setting_list *list)
{
 *list=(bb_setting_list){.count=100,.current=91,.items=calloc(100,sizeof(*list->items)),.apply=apply_many};
 assert(list->items);
 for(int i=0;i<100;i++)list->items[i]=(bb_setting_option){"A long display name shared by choices with different stored values",1000+i};
}
static unsigned picky_count(void){return 2;}
static bool picky_read(unsigned i,bb_settings_row *r)
{
 *r=i?(bb_settings_row){.id=1,.label="Mode",.value=picky_v?"On":"Off",.kind=BB_ROW_VALUE,.source=BB_SOURCE_SYSTEM,.option_count=2}
    :(bb_settings_row){.id=0,.label="Quality",.value=picky_names[picky_v],.kind=BB_ROW_VALUE,.source=BB_SOURCE_SYSTEM,.option_count=5};
 return true;
}
static void picky_change(int id,int d){(void)id;picky_v=(picky_v+5+d)%5;picky_changes++;}
static const char *picky_name(int id,unsigned i){return id==0 && i<5?picky_names[i]:NULL;}
static bool picky_open(const bb_settings_context *c){(void)c;return true;}
static void picky_quiet(int v){(void)v;}
static const bb_settings_ops picky_ops={.open=picky_open,.count=picky_count,.read=picky_read,.change=picky_change,.clear=picky_quiet,.reset=(void (*)(bb_settings_reset))picky_quiet,.option_name=picky_name};
static const bb_system_t picky={.id="picky",.name="Picky",.settings_model=&picky_ops};
static const char *const desc_names[]={"A","B","C","D"};
static const bb_setting_desc desc_rows[]={{.key="q",.label="Palette",.values=desc_names,.kind=BB_SET_CHOICE,.models=BB_MODEL_ALL,.nvalues=4},
 {.key="t",.label="Smooth",.kind=BB_SET_TOGGLE,.models=BB_MODEL_ALL}};
static int desc_value(unsigned i){return i?1:desc_v;}
static void desc_change(unsigned i,int d){if(!i)desc_v=(desc_v+4+d)%4;}
static const bb_system_t descsys={.id="desc",.name="Desc",.settings=desc_rows,.nsettings=2,.setting_value=desc_value,.setting_change=desc_change};
static int hidden_value(unsigned i){(void)i;return -1;}
static void unexpected_open(const char *key){(void)key;assert(0);}
static void unexpected_clear(unsigned i){(void)i;assert(0);}
static void unexpected_change(unsigned i,int d){(void)i;(void)d;assert(0);}
static unsigned raise_frames;
static void raise_probe(void *ud){(void)ud;assert(ui_top_raised()==0);raise_frames++;}
static void value_picker_checks(void)
{
 static settings_state s;static settings_cached_row cache[SETTINGS_ROWS];
 memset(&s,0,sizeof(s));s.rows=cache;
 /* the A button: 2-3 choices change in place, 4 or more (and pages) open */
 test_sd_fonts=2;test_sd_icons=0;config_customize_defaults();room_show_hands=true;
 assert(push(&s,PAGE_TOP,NULL) && push(&s,PAGE_CUSTOMIZE,NULL));
 int icon;const char *label;
 label=a_button(&s,"Paper",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN && s.rows[find_label(&s,"Paper")].shown[0]);
 assert(strstr(s.rows[find_label(&s,"Paper")].shown,">") && !strcmp(s.rows[find_label(&s,"Paper")].row.value,"Theme"));   /* ">" only on what is shown */
 label=a_button(&s,"Font",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN);
 label=a_button(&s,"Icons",&icon);assert(!strcmp(label,"Change") && icon==UI_ICON_CHANGE && !s.rows[find_label(&s,"Icons")].shown[0]);   /* Theme, Hand-drawn, Clean */
 label=a_button(&s,"Button style",&icon);assert(!strcmp(label,"Change") && icon==UI_ICON_CHANGE);
 label=a_button(&s,"Auto-dim bottom",&icon);assert(!strcmp(label,"Change") && icon==UI_ICON_CHANGE);
 label=a_button(&s,"Theme",&icon);assert(theme_count()>=4 && !strcmp(label,"Open") && icon==UI_ICON_OPEN);
 label=a_button(&s,"FF keys",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN);
 label=a_button(&s,"Hands",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN);room_show_hands=false;   /* a page */
 test_sd_icons=1;build_rows(&s);
 label=a_button(&s,"Icons",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN && strstr(s.rows[find_label(&s,"Icons")].shown,">"));   /* an SD pack makes it 4 */
 /* Paper: previews as you scroll, B puts it back, A keeps it, X is Theme */
 config_paper_style_set(-1);build_rows(&s);
 PICK(paper_probe,KEY_DOWN,0,KEY_DOWN,0,KEY_B);pick_open(&s,"Paper");
 assert(pick_saw(0) && pick_saw(1) && config_paper_style()==-1);
 PICK(paper_probe,KEY_DOWN,0,KEY_DOWN,0,KEY_A);pick_open(&s,"Paper");
 assert(config_paper_style()==1 && !strcmp(s.rows[find_label(&s,"Paper")].row.value,"Blue grid"));
 PICK(paper_probe,KEY_X,0,KEY_A);pick_open(&s,"Paper");assert(config_paper_style()==-1);   /* X: Theme */
 config_paper_style_set(2);
 PICK(paper_probe,KEY_X,0,KEY_B);pick_open(&s,"Paper");assert(config_paper_style()==2);      /* B after X: back to what was saved */
 config_paper_style_set(-1);
 /* Font: a name the card no longer has stays saved when B closes the picker */
 test_sd_fonts=2;config_ui_font_set_id("sd:ghost");build_rows(&s);
 PICK(NULL,KEY_DOWN,0,KEY_B);pick_open(&s,"Font");assert(!strcmp(config_ui_font_id(),"sd:ghost"));
 PICK(NULL,KEY_DOWN,0,KEY_DOWN,0,KEY_A);pick_open(&s,"Font");
 assert(!strcmp(config_ui_font_id(),bb_customize_fonts[1].id) && !strcmp(s.rows[find_label(&s,"Font")].row.value,bb_customize_fonts[1].label));
 PICK(NULL,KEY_X,0,KEY_A);pick_open(&s,"Font");assert(!config_ui_font_id()[0]);
 PICK(NULL,KEY_UP,0,KEY_A);pick_open(&s,"Font");assert(!strcmp(config_ui_font_id(),"sd:My Font"));   /* Up from Theme wraps to the last drop-in */
 /* A removed SD font id survives B cancel even after scrolling down to another font and back up to Theme. */
 config_ui_font_set_id("sd:ghost");build_rows(&s);
 PICK(NULL,KEY_DOWN,0,KEY_UP,0,KEY_B);pick_open(&s,"Font");assert(!strcmp(config_ui_font_id(),"sd:ghost"));
 config_customize_defaults();test_sd_fonts=test_sd_icons=0;
 /* the hotkeys: A opens the button pairs this console can hold and steps to the chosen one */
 build_rows(&s);
 int ff=find_label(&s,"FF keys"),before=bb_settings_hotkey_get(0);assert(ff>=0);
 PICK(NULL,KEY_DOWN,0,KEY_B);pick_open(&s,"FF keys");assert(bb_settings_hotkey_get(0)==before);
 PICK(NULL,KEY_DOWN,0,KEY_A);pick_open(&s,"FF keys");assert(bb_settings_hotkey_get(0)!=before);
 bb_settings_hotkey_default(0);
 assert(pop(&s));
 /* Hands: skin tone and gloves preview, B restores */
 static settings_state h;static settings_cached_row hcache[SETTINGS_ROWS];memset(&h,0,sizeof(h));h.rows=hcache;
 page_only(&h,PAGE_HANDS,NULL);
 label=a_button(&h,"Skin tone",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN);
 label=a_button(&h,"Gloves",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN);
 g_cfg.hand_skin=0;g_cfg.hand_glove=0;
 PICK(skin_probe,KEY_DOWN,0,KEY_DOWN,0,KEY_B);pick_open(&h,"Skin tone");assert(pick_saw(1) && pick_saw(2) && g_cfg.hand_skin==0);
 PICK(skin_probe,KEY_DOWN,0,KEY_DOWN,0,KEY_A);pick_open(&h,"Skin tone");assert(g_cfg.hand_skin==2 && !strcmp(h.rows[find_label(&h,"Skin tone")].row.value,hand_skin_name[2]));
 PICK(NULL,KEY_DOWN,0,KEY_A);pick_open(&h,"Gloves");assert(g_cfg.hand_glove==1);
 g_cfg.hand_skin=g_cfg.hand_glove=0;
 /* a system row of 4 or more names its choices; A steps the setting there (the short way round), B changes nothing */
 static settings_state y;static settings_cached_row ycache[SETTINGS_ROWS];memset(&y,0,sizeof(y));y.rows=ycache;
 picky_v=picky_changes=0;
 assert(push(&y,PAGE_SYSTEM,&picky));
 label=a_button(&y,"Quality",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN && strstr(y.rows[find_label(&y,"Quality")].shown,">"));
 label=a_button(&y,"Mode",&icon);assert(!strcmp(label,"Change") && icon==UI_ICON_CHANGE);   /* two choices */
 PICK(NULL,KEY_DOWN,0,KEY_B);pick_open(&y,"Quality");assert(picky_v==0 && !picky_changes);
 PICK(NULL,KEY_DOWN,0,KEY_DOWN,0,KEY_A);pick_open(&y,"Quality");assert(picky_v==2 && picky_changes==2 && !strcmp(y.rows[find_label(&y,"Quality")].row.value,"Mid"));
 picky_v=0;picky_changes=0;build_rows(&y);
 PICK(NULL,KEY_UP,0,KEY_A);pick_open(&y,"Quality");assert(picky_v==4 && picky_changes==1);   /* Off -> Max: one step back */
 {bb_settings_row mode=y.rows[find_label(&y,"Mode")].row;picky_v=0;assert(activate(&y,&mode,1,true) && picky_v==1);}   /* A on a 2-choice row still changes it */
 char compact_a[96],compact_b[96];
 const char *one="Silent Hill (Japan) [T-Chinese v1.0].bin",*two="Silent Hill (Japan) [T-Chinese v2.0].bin";
 assert(strstr(compact_choice(one,1,compact_a,sizeof(compact_a)),"v1.0].bin"));
 assert(strstr(compact_choice(two,2,compact_b,sizeof(compact_b)),"v2.0].bin"));
 assert(strcmp(compact_a,compact_b));
 assert(strstr(compact_choice("寂静岭中文汉化第二版.bin",3,compact_a,sizeof(compact_a)),"第二版.bin"));
 bb_settings_row many={.id=0,.label="Many",.kind=BB_ROW_VALUE,.choices=many_choices};
 settings_apt_hook=pick_apt;
 PICK(NULL,KEY_DOWN,0,KEY_B);assert(open_picker(&y,&many) && !applied);
 PICK(NULL,KEY_DOWN,0,KEY_A);assert(open_picker(&y,&many) && applied==1092);
 settings_apt_hook=NULL;fake_down=fake_held=0;
 system_open(&y,NULL);
 /* a descriptor system (no adapter): the same card from its values */
 static settings_state d;static settings_cached_row dcache[SETTINGS_ROWS];memset(&d,0,sizeof(d));d.rows=dcache;
 desc_v=0;page_only(&d,PAGE_SYSTEM,&descsys);
 label=a_button(&d,"Palette",&icon);assert(!strcmp(label,"Open") && icon==UI_ICON_OPEN);
 label=a_button(&d,"Smooth",&icon);assert(!strcmp(label,"Change") && icon==UI_ICON_CHANGE);
 PICK(NULL,KEY_DOWN,0,KEY_DOWN,0,KEY_DOWN,0,KEY_A);pick_open(&d,"Palette");assert(desc_v==3 && !strcmp(d.rows[find_label(&d,"Palette")].row.value,"D"));
 /* Display order must not renumber the core's saved profile keys. */
 {
  static const bb_setting_desc unordered[]={
   {.key="rewind",.label="Rewind",.category=BB_CAT_SAVES,.models=BB_MODEL_ALL},
   {.key="screen_size",.label="Screen size",.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL},
   {.key="buttons",.label="Button mappings",.category=BB_CAT_CONTROLS,.models=BB_MODEL_ALL,.kind=BB_SET_ACTION},
   {.key="filter",.label="Smoothing",.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL},
   {.key="cheats",.label="Cheats",.category=BB_CAT_CHEATS,.models=BB_MODEL_ALL,.kind=BB_SET_ACTION}};
  bb_system_t game=descsys;game.settings=unordered;game.nsettings=5;game.setting_clear=clear_descriptor;
  for(int mode=0;mode<3;mode++){
   d.context=(bb_settings_context){.game=mode!=0,.running=mode==2};
   d.ops_system=&game;
   page_only(&d,PAGE_SYSTEM,&game);
   assert(d.count==(mode==2?9:mode==1?9:7) && level(&d)->selected==1);
   const char *expected[]={"Picture","Screen size","Smoothing","Controls","Button mappings","Saves","Rewind","Cheats","Cheats"};
   int core_n=mode==2?5:d.count;
   for(int i=0;i<core_n;i++)assert(!strcmp(d.rows[i].row.label,expected[i+(mode==2 && i>=3?2:0)]));
   if(mode==2){
    assert(!strcmp(d.rows[5].row.label,"Sound") && d.rows[5].row.kind==BB_ROW_HEADING);
    assert(d.rows[6].row.id==APP_AUDIO_BOOST && !strcmp(d.rows[6].row.label,"Audio boost"));
    assert(!strcmp(d.rows[7].row.label,"Screen") && d.rows[7].row.kind==BB_ROW_HEADING);
    assert(d.rows[8].row.id==APP_AUTO_DIM && !strcmp(d.rows[8].row.label,"Auto-dim bottom"));
    assert(!strcmp(d.rows[8].row.value,"Auto (On)"));
    assert(d.rows[8].row.describe_long_value);   /* name and value do not fit one line: the explanation stays */
    /* System with auto_dim_off=true (PlayStation) shows Auto (Off) in-game, cycles Auto->On->Off->Auto, X resets to Auto. */
    bb_system_t ps1_like=game;ps1_like.auto_dim_off=true;
    page_only(&d,PAGE_SYSTEM,&ps1_like);
    assert(!strcmp(d.rows[8].row.value,"Auto (Off)"));
    assert(activate(&d,&d.rows[8].row,1,true) && config_auto_dim()==1);
    build_rows(&d);assert(!strcmp(d.rows[8].row.value,"On"));
    assert(activate(&d,&d.rows[8].row,1,true) && config_auto_dim()==0);
    build_rows(&d);assert(!strcmp(d.rows[8].row.value,"Off"));
    assert(activate(&d,&d.rows[8].row,1,true) && config_auto_dim()==-1);
    build_rows(&d);assert(!strcmp(d.rows[8].row.value,"Auto (Off)"));
    assert(activate(&d,&d.rows[8].row,1,true) && config_auto_dim()==1);
    clear_row(&d,&d.rows[8].row);assert(config_auto_dim()==-1);
    page_only(&d,PAGE_SYSTEM,&game);
   }
   assert(d.rows[1].row.id==1 && d.rows[2].row.id==3);
   if(mode!=2)assert(d.rows[4].row.id==2);
   if(mode==1)assert(d.rows[8].row.id==4);
   assert(d.rows[mode==2?4:6].row.id==0 && reset_scope(&d));
   descriptor_cleared=0;descriptor_answer=-1;reset(&d);assert(!descriptor_cleared);
   descriptor_answer=1;reset(&d);assert(descriptor_cleared==15);
   descriptor_answer=0;
   d.ops_system=NULL;
  }
 }
 /* Pause owns the game profile. Hidden descriptors must never receive an edit. */
 {
  bb_system_t hidden=descsys;
  hidden.settings_open=unexpected_open;hidden.setting_value=hidden_value;
  hidden.setting_change=unexpected_change;hidden.setting_clear=unexpected_clear;
  d.context=(bb_settings_context){.game=true,.running=true,.title="Test"};
  assert(system_open(&d,&hidden));
  page_only(&d,PAGE_SYSTEM,&hidden);assert(!d.count);
  bool resume=false;
  const u32 keys[]={KEY_X,KEY_A,KEY_LEFT,KEY_RIGHT};
  for(unsigned i=0;i<sizeof(keys)/sizeof(*keys);i++)assert(settings_act(&d,keys[i],NULL,&resume));
  assert(system_open(&d,NULL));
 }
 /* the top screen stays where it is while Settings draws a description (no raise, no strip behind the slip) */
 static settings_state v;static settings_cached_row vcache[SETTINGS_ROWS];memset(&v,0,sizeof(v));v.rows=vcache;
 page_only(&v,PAGE_CUSTOMIZE,NULL);assert(v.desc_lines>0);
 v.top=raise_probe;v.backdrop=(ui_destination){.userdata=&v,.draw_top=settings_backdrop};
 host_text_begin();draw_top(&v);host_text_on=false;assert(raise_frames==1 && ui_top_raised()==0);
 settings_tag_row(&v);   /* the box itself draws with nothing raised either */
 assert(ui_top_raised()==0);
 puts("PASS: value picker: 4+ choices open (chevron icon, \">\" on the row), 2-3 change in place; Paper / Font / Icons / hands preview, B restores, A keeps; system rows step to the chosen one; nothing raises the top screen");
}
static void look_switch_checks(void)
{
 static settings_state s;static settings_cached_row cache[SETTINGS_ROWS];
 s.rows=cache;g_cfg.theme=theme_from_saved_id("night");
 assert(push(&s,PAGE_TOP,NULL) && push(&s,PAGE_CUSTOMIZE,NULL));
 assert(find_label(&s,"Look")<0 && find_label(&s,"Room style")<0);
 level(&s)->selected=find_label(&s,"Theme");int depth=s.depth,selected=level(&s)->selected;
 assert(!strcmp(s.rows[selected].row.value,"Room (Night)"));
 /* Right goes through every theme once and comes back: Room (Night), PSX3D, Simple, Room (Day), Room (Night). */
 static const char *const order[]={"psx3d","simple","day","night"};
 for(int i=0;i<4;i++) {
  bb_settings_row row=s.rows[selected].row;
  assert(activate(&s,&row,1,false));build_rows(&s);
  assert(!strcmp(theme()->id,order[i]) && !strcmp(s.rows[selected].row.value,theme()->name));
  assert(s.depth==depth && level(&s)->page==PAGE_CUSTOMIZE && level(&s)->selected==selected && count_id(&s,APP_THEME)==1);
 }
 bb_settings_row row=s.rows[selected].row;assert(activate(&s,&row,-1,false));build_rows(&s);
 assert(!strcmp(theme()->id,"day") && theme_look()==BB_LOOK_ROOM);
 g_cfg.theme=theme_default();theme_menu_refresh();
 puts("PASS: one Theme row cycles Room (Day), Room (Night), PSX3D and Simple and keeps the Settings page and selection");
}
static void room_failure_checks(void)
{
 static settings_cached_row cache[SETTINGS_ROWS];
 settings_state s={.rows=cache};
 assert(push(&s,PAGE_TOP,NULL) && push(&s,PAGE_CUSTOMIZE,NULL));
 int day=theme_default(), simple=theme_from_saved_id("simple"), psx3d=theme_from_saved_id("psx3d");
 theme_select(simple);
 g_cfg.hand_skin=3;
 config_result old_status=config_status;
 config_status=CONFIG_MISSING;
 accept_customize_reset=true;
 const unsigned requested=config_asked_seq;
 room_available=room_loaded=false;
 const int prepares=shelf_prepares, cases=bookcases, opens=room_opens;
 bb_settings_row row={.id=APP_THEME};
 confirm_step=0;
 assert(!activate(&s,&row,1,false));
 assert(g_cfg.theme==simple && theme_saved_index()==simple && config_asked_seq==requested);
 confirm_step=0;
 reset(&s);
 assert(g_cfg.theme==simple && g_cfg.hand_skin==3 && theme_saved_index()==simple && config_asked_seq==requested);
 assert(room_opens==opens+2 && shelf_prepares==prepares && bookcases==cases);

 // Boot and post-game restore try the saved Room. The fallback survives an unrelated config save.
 theme_select(day);
 assert(!menu_look_apply(day,MENU_LOOK_RESUME));
 assert(theme_look()==BB_LOOK_SIMPLE && theme_saved_index()==day && !ui_wants_3d);
 char *text=config_text();assert(text && !strstr(text,"theme=simple"));free(text);
 theme_select(theme_from_saved_id("night"));
 assert(!menu_look_apply(g_cfg.theme,MENU_LOOK_RESUME));
 text=config_text();assert(text && strstr(text,"theme=night\n"));free(text);

 // A successful Room preview prepares its bookcase. Cancel can return to either original look.
 theme_select(psx3d);
 room_available=true;
 assert(menu_look_apply(day,MENU_LOOK_PREVIEW));
 assert(room_loaded && ui_wants_3d && shelf_prepares==prepares+1 && bookcases==cases+1);
 assert(theme_saved_index()==psx3d && menu_look_apply(psx3d,MENU_LOOK_RESUME) && !room_loaded);
 theme_select(day);
 assert(menu_look_apply(day,MENU_LOOK_RESUME));
 assert(menu_look_apply(simple,MENU_LOOK_PREVIEW) && room_loaded);
 room_available=false;
 assert(menu_look_apply(day,MENU_LOOK_RESUME) && room_loaded && theme_saved_index()==day);
 assert(menu_look_apply(psx3d,MENU_LOOK_SELECT) && !room_loaded && theme_saved_index()==psx3d);
 room_available=true;
 confirm_step=0;
 reset(&s);
 assert(g_cfg.theme==day && room_loaded && theme_saved_index()==day && g_cfg.hand_skin==1);
 accept_customize_reset=false;
 config_status=old_status;
 puts("PASS: rejected Theme and Reset preserve the active and saved look; restore and preview keep their preference");
}
#ifndef BB_SETTINGS_EQ
static bool switch_test(bool system){opened=!system;return true;}
static void scope_checks(void)
{
 settings_state s={.from_game=true,.ops=&test_ops,.ops_system=&one,.switch_model=switch_test};
 s.context.game=true;
 s.rows=calloc(SETTINGS_ROWS,sizeof(*s.rows));assert(s.rows);
 page_only(&s,PAGE_SYSTEM,&one);
 assert(scope_available(&s) && s.context.game && !s.scope_focus);
 assert(!scope_keys(&s,KEY_UP,false) && s.scope_focus);
 assert(!scope_keys(&s,KEY_RIGHT,false) && !s.context.game && !opened);
 bool changed=false,recommended=false;
 for(int i=0;i<s.count;i++){
  const bb_settings_row *r=&s.rows[i].row;
  if(r->id==2)changed=r->tag_note && !strcmp(r->tag_note,"Source: This game");
  if(r->id==1)recommended=r->tag_note && !strcmp(r->tag_note,"Source: Recommended");
 }
 assert(changed && recommended);
 assert(!scope_keys(&s,KEY_DOWN,false) && !s.scope_focus);
 assert(scope_keys(&s,KEY_RIGHT,false)==KEY_RIGHT);
 page_only(&s,PAGE_ADVANCED,&one);
 assert(scope_available(&s) && !s.context.game);
 assert(!scope_keys(&s,KEY_UP,false) && !scope_keys(&s,KEY_LEFT,false));
 assert(s.context.game && opened);
 s.from_game=false;
 assert(!scope_available(&s));
 free(s.rows);
 bb_profile p={.count=2,.value={2,0},.inherited={1,0},.overrides=1,.game_path="game.ini"},held;
 bb_profile_scope(&p,&held,true);
 assert(!p.game_path[0] && p.value[0]==1 && !p.overrides);
 p.value[0]=0;p.value[1]=1;p.system_values=2;
 bb_profile_scope(&p,&held,false);
 assert(!strcmp(p.game_path,"game.ini") && p.overrides==1 && p.value[0]==2 && p.value[1]==1);
 assert(p.inherited[0]==0 && p.inherited[1]==1 && p.system_values==2);
}
int main(void){
 assert(bb_text_open());   /* the description table: rows carry its keys */
 assert(!FT_Init_FreeType(&ft));   /* the fonts first: building a page measures its descriptions */
 assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));
 assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 assert(!FT_Set_Pixel_Sizes(title_face,0,30));assert(!FT_Set_Pixel_Sizes(body_face,0,30));
 scope_checks();
 appearance_lifecycle_check();
 look_switch_checks();icons_font_checks();value_picker_checks();
 room_failure_checks();
 assert(!strcmp(bb_settings_source_name(BB_SOURCE_RECOMMENDED),"Recommended"));
 assert(!strcmp(bb_settings_source_name(BB_SOURCE_ALL),"All systems"));
 /* Measure actual Unicode glyphs in the SDK substitute, including the middle
    dot used by scope paths. Byte-wise measurement must fail these controls. */
 const char *utf8[]={"A", "\xc2\xb7", "\xc3\xa9", "\xe2\x86\x92", "\xf0\x9f\x8d\x9e"};
 const u32 points[]={65,183,233,8594,127838};
 for(unsigned i=0;i<sizeof(points)/sizeof(*points);i++) {
  C2D_Text text; C2D_TextParse(&text,NULL,utf8[i]);float measured;
  C2D_TextGetDimensions(&text,.5f,.5f,&measured,NULL);
  float expected=.5f*C2D_FontGetCharWidthInfo(NULL,C2D_FontGlyphIndexFromCodePoint(NULL,points[i]))->charWidth;
  assert(fabsf(measured-expected)<.001f);
 }
 text_table_checks();desc_frame_cost_checks();tree_checks();navigation_checks();
 settings_state dbg_state={0};
 dbg_state.depth=1;dbg_state.levels[0].page=PAGE_TOP;dbg_state.rows=calloc(SETTINGS_ROWS,sizeof(*dbg_state.rows));state_ptr=&dbg_state;active=true;
 assert(settings_ui_debug_key("debug-on")&&settings_ui_debug_capture());
 assert(!settings_ui_debug_key("down"));assert(settings_ui_debug_key("debug-off")&&!settings_ui_debug_capture());active=false;free(dbg_state.rows);dbg_state.rows=NULL;state_ptr=NULL;
 host_menu_frames=4;confirm_step=0;assert(settings_ui_run(true,NULL));host_menu_frames=-1;
 assert(settings_ui_cheats()&&seen_cheats==&test_cheats);
 bb_settings_context stopped={0};host_menu_frames=4;assert(!run_model(&one,&stopped,NULL,NULL,NULL));host_menu_frames=-1;
 // Library SELECT and remote Settings pass the menu dispatcher itself.
 // Exercise the real Settings top and ui.c dispatcher, not only its card.
 host_render_top=true;host_menu_frames=4;confirm_step=0;
 assert(!settings_ui_run(false,ui_menu_top));host_menu_frames=-1;
 assert(host_scene_count>0);assert(ui_dialog_scene_set(NULL)==NULL);
 ui_destination parent={.userdata=&parent_frames,.draw_top=parent_top};
 assert(ui_dialog_scene_set(&parent)==NULL);
 host_menu_frames=4;confirm_step=0;assert(!settings_ui_run(false,ui_menu_top));host_menu_frames=-1;
 assert(parent_frames==0);assert(ui_dialog_scene_set(NULL)==&parent);
 // An indirect alias also cycles through the dispatcher: no pointer special case.
 unsigned painted=host_scene_count;host_menu_frames=4;confirm_step=0;
 bb_settings_run(NULL,&stopped,dispatcher_alias,NULL);host_menu_frames=-1;
 assert(host_scene_count>painted);
 // Room entry/exit/tick and its concrete non-NULL backdrop.
 parent_frames=0;host_menu_key=0;host_menu_frames=20;confirm_step=0;
 ui_destination room={&parent_frames,room_enter_test,room_leave_test,room_tick_test,room_settled_test,close_top};
 bb_settings_room_run(&room,NULL);host_menu_frames=-1;host_menu_key=0;
 assert(parent_frames && room_enters==1 && room_leaves==1 && room_ticks);
 assert(ui_dialog_scene_set(NULL)==NULL);
 // X Options: the real game-scoped wrapper, concrete top, and nested-run refusal.
 resume_requested=false;parent_frames=0;host_menu_frames=20;confirm_step=0;
 bb_settings_game(&one,"test.gba","test","Test",nested_top,&parent_frames);
#if BB_PS1_FOLDERS
 assert(nested_waits==1);
#endif
 host_menu_frames=-1;host_menu_key=0;assert(parent_frames && !active && !state_ptr);
#ifdef SHARE_TOP_TEST
 parent_frames=0;host_menu_frames=20;confirm_step=0;
 bb_settings_run(NULL,&stopped,share_over_settings,NULL);
 host_menu_frames=-1;host_menu_key=0;assert(parent_frames && !active);
#endif
#if BB_PS1_FOLDERS
 settings_move_checks();
#endif
 puts("Settings backdrops PASS: indirect dispatcher cycle, nested refusal, room lifecycle, X Options concrete top, production Share top over Settings");
 maximum_value_checks();paging_reset_input_checks();settings_lifecycle_checks();value_inspection_checks();room_cue_checks();paper_line_checks();paper_same_everywhere_checks();flicker_checks();press_counts();
 host_render_top=false;
 FT_Done_Face(title_face);FT_Done_Face(body_face);FT_Done_FreeType(ft);
 puts("Settings production pages, navigation, game scope, sources, highlighter and flicker regression PASS");return 0;
}

#endif
