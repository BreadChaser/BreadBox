/* Real home navigation and touch dispatch; the scene is an external boundary. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "ui.h"
#include "uisound.h"
#include "home_model.h"
#include "list_look.h"
#include "home_view.h"
#include "ui_motion.h"
#include "bb_update.h"
#include "hands.h"
#include "home_presentation.h"
#include "last_picture.h"
#include "postcards.h"
#include "platform_video.h"
#include "scene.h"
#include "ui_format.h"
#include "ui_pause.h"
#include "ui_trace_views.h"
#include "../looks/paint.h"
void ui_trace_viewport(int first,int count){(void)first;(void)count;}
void ui_trace_target(int id,int x,int y,int w,int h){(void)id;(void)x;(void)y;(void)w;(void)h;}
psx3d_config g_cfg;
#include "../../app/ui/theme.c"
#include "../../app/ui/look_theme.c"
#include "../../app/ui/home_model.c"
#include "../../app/ui/list_look.c"
static bool have_games=true,cont_ok=true,room_quit_on;
static int sel_id=E_LIBRARY,ntiles;
typedef struct {int id;} tile_t;
static tile_t tiles[6];
static room_file file;
static room_view room;
#define HOME_PLAY_TOGETHER 0
static unsigned sound;
void sfx_play(int n){sound=(sound^(unsigned)(n+1))*16777619u;}
static int tab_hit=-1;static touchPosition touch;
void hidTouchRead(touchPosition *p){*p=touch;}
int ui_tabs_hit(int n,u32 keys){(void)n;return keys&KEY_TOUCH?tab_hit:-1;}
u32 ui_bar_input(const ui_button_t *b,int n,u32 k){(void)b;(void)n;return k;}
u32 ui_moved(u32 k){return k&~KEY_A;}   /* ui.c: a move with A is the move only (no hand-over here) */
static bb_home_picture home_list_picture(void)
{
 const bb_home_place *p=bb_home_place_at(room.focus);
 return (bb_home_picture){.have_continue=have_games && cont_ok,.action=room_quit_on?E_QUIT:p->action};
}
#include "page_turn.h"
#ifndef HOME_SLOT_SWITCH   /* home.c: Home's slot switch (off; a pick needs Save Slots anyway) */
#define HOME_SLOT_SWITCH 0
#endif
#include "home-controller.inc"

/* Draw the real Room component with the GPU, assets and card data stubbed. */
#define ROOM_QUIT_PLACE (ROOM_BOARD + 1)
static float room_intro = 1, fade;
static bool room_loading, no_title, cont_tex_ok, card_tex_ok;
static C3D_Tex cont_tex, card_tex;
static int cont_band;
static u32 cont_saved;
static const char *cont_stamp;
static const char *cont_title(void) { return ""; }
static void place_rows(shelf_card *card, int place) { (void)card; (void)place; }
void pc_continue_card(const pc_continue *card) { (void)card; assert(false); }
void ui_tabs_icons(const ui_button_t *buttons, int count, int lit)
{ (void)buttons; (void)count; (void)lit; assert(false); }

/* The top and other screens are outside this test and discarded by the linker. */
#define SYSCLOCK_ARM11 268123480
extern u64 svcGetSystemTick(void);
extern const hands_clip *room_picker(float *t);
/* The Room's GPU scene (room.h declares it for the console only; in the console build it is home.bbh behind room_home_stub.c). */
extern void room_hands_use_track(const hands_track *k, float now);
extern void room_scene_draw(const room_view *v, const hands_clip *hands, float hands_t);
extern void room_scene_overlay_begin(void);
extern void room_scene_overlay_end(void);
extern u32 accent(int i, u8 alpha);
const char *slow_mode_notice(bool show) { (void)show; return NULL; }
void ui_notice(const char *text, int frames) { (void)text; (void)frames; }
#include "../../app/ui/components/home.inc"

static void check_wall_bottom(void)
{
 const int walls[] = { ROOM_POSTER, ROOM_BOARD };
 const int modes[] = { ROOM_GO, ROOM_AT };
 for (unsigned i = 0; i < sizeof(walls) / sizeof(walls[0]); i++) {
  for (unsigned j = 0; j < sizeof(modes) / sizeof(modes[0]); j++) {
   room = (room_view){ .file = &file, .mode = modes[j], .place = walls[i], .focus = ROOM_LIBRARY };
   ndrawn = 0;
   room_bottom();
   assert(ndrawn == 2 && !strcmp(drawn[0], ""));
   assert(!strcmp(drawn[1], theme_is_room() ? "Room" : "Home"));
  }
 }
}

static unsigned step;
static void key(u32 keys)
{
 int action=room_input(keys);
 printf("%u key=%u mode=%d focus=%d place=%d quit=%d selected=%d action=%d sound=%u\n",step++,keys,room.mode,room.focus,room.place,room_quit_on,sel_id,action,sound);
 if(room.mode==ROOM_GO)room.mode=ROOM_AT;
 if(room.mode==ROOM_BACK)room.mode=ROOM_HOME;
}
static void check_vertical(bool available)
{
 const int entries[] = {E_CONTINUE, E_LIBRARY, E_TOGETHER, E_SETTINGS, E_SHARE, E_QUIT};
 const int first = available ? 0 : 1, last = sizeof(entries) / sizeof(*entries) - 1;
 have_games = cont_ok = available;
 layout();
 room = (room_view){.file=&file, .mode=ROOM_HOME, .focus=ROOM_LIBRARY};
 room_quit_on = false;
 sel_id = E_LIBRARY;
 for (int step = 0, row = 1; step < 2 * (last - first + 1); step++) {
  if (step < last - first + 1) {
   row = row == last ? first : row + 1;
   assert(room_input(KEY_DDOWN | KEY_A) == -1);
  } else {
   row = row == first ? last : row - 1;
   assert(room_input(KEY_DUP | KEY_A) == -1);
  }
  assert(room.mode == ROOM_HOME && home_list_picture().action == entries[row]);
 }
}

/* List looks only (the Room's sideways moves differ on purpose): Left and Right through the production controller do
   nothing in PSX3D's list and only step between paired tiles in Simple; and when the Continue save goes away while
   Home shows, the focus lands on a valid entry without a key. */
static void check_list_sideways_and_recovery(void)
{
 if(theme_is_room())return;
 const unsigned sound_before=sound;   /* the observations compare sound hashes across looks; this check must not move it */
 for(int available=0;available<2;available++) {
  have_games=cont_ok=available;layout();
  for(int start=0;start<bb_home_count(available);start++)for(int d=LIST_LEFT;d<=LIST_RIGHT;d++) {
   const bb_home_place *p=bb_home_at(start,available);
   room=(room_view){.file=&file,.mode=ROOM_HOME,.focus=p->place<0?ROOM_SHARE:p->place};room_quit_on=p->action==E_QUIT;sel_id=p->action;
   bb_home_picture before=home_list_picture();
   int expected=list_look_home_move(&before,d);
   if(theme_look()==BB_LOOK_PSX3D)assert(expected==-1);
   assert(room_input(d==LIST_LEFT?KEY_DLEFT:KEY_DRIGHT)==-1 && room.mode==ROOM_HOME);
   assert(home_list_picture().action==(expected<0?p->action:expected));
  }
 }
 have_games=cont_ok=1;layout();
 room=(room_view){.file=&file,.mode=ROOM_HOME,.focus=ROOM_CONTINUE};room_quit_on=false;sel_id=E_CONTINUE;
 cont_ok=0;layout();
 assert(room_input(0)==-1 && room.mode==ROOM_HOME && room.focus!=ROOM_CONTINUE && tile_of(room.focus)>=0);
 assert(bb_home_find(home_list_picture().action));
 have_games=cont_ok=1;layout();sound=sound_before;
}

int main(int argc,char **argv)
{
 assert(argc==2);g_cfg.theme=theme_from_saved_id(argv[1]);
 check_wall_bottom();
 check_vertical(false);
 check_vertical(true);
 check_list_sideways_and_recovery();
 for(int available=0;available<2;available++) {
  have_games=cont_ok=available;layout();room=(room_view){.file=&file,.mode=ROOM_HOME,.focus=ROOM_LIBRARY};room_quit_on=false;sel_id=E_LIBRARY;
  const u32 dirs[]={KEY_UP,KEY_DOWN,KEY_L,KEY_R};
  for(int start=0;start<bb_home_count(available);start++)for(unsigned d=0;d<sizeof(dirs)/sizeof(*dirs);d++) {
   const bb_home_place *p=bb_home_at(start,available);room.mode=ROOM_HOME;room.focus=p->place<0?ROOM_SHARE:p->place;room_quit_on=p->action==E_QUIT;sel_id=p->action;
   key(dirs[d]);key(KEY_A);key(KEY_B);
  }
  room.mode=ROOM_HOME;room_quit_on=false;room.focus=ROOM_LIBRARY;
  for(int i=0;i<bb_home_count(available);i++) {
   const bb_home_place *p=bb_home_at(i,available);room.mode=ROOM_HOME;
   if(theme_is_room()){tab_hit=i;touch=(touchPosition){320*i/bb_home_count(available)+1,220};}
   else {bb_home_picture h=home_list_picture();int r[4];list_look_home_bounds(&h,i,r);touch=(touchPosition){r[0]+r[2]/2,r[1]+r[3]/2};}
   /* The physical touch maps to this place; observations compare logical input. */
   int action=room_input(KEY_TOUCH);printf("%u touch=%d mode=%d focus=%d quit=%d action=%d sound=%u\n",step++,p->action,room.mode,room.focus,room_quit_on,action,sound);
   action=room_input(KEY_TOUCH);printf("%u touch=%d mode=%d focus=%d quit=%d action=%d sound=%u\n",step++,p->action,room.mode,room.focus,room_quit_on,action,sound);
   room.mode=ROOM_HOME;
  }
 }
 if(theme_is_room()) {   /* the turn follows the bar: right = a later page = in, left = back; only a move the player asked for turns, once */
  have_games=cont_ok=1;layout();
  int tabs[ROOM_PLACES],n=room_tabs(tabs);
  assert(n>=4);
#define FRESH(place,quit) (room=(room_view){.file=&file,.mode=ROOM_HOME,.focus=(place)},room_quit_on=(quit),sel_id=tiles[tile_of((place))].id,page_turn_host=(page_turn_host_t){0})
#define TURNS(open,close) assert(page_turn_host.opened==(open) && page_turn_host.closed==(close))
  for(int i=0;i+1<n;i++) {   /* every neighbouring pair, both ways (the place ids are not in bar order) */
   FRESH(tabs[i],false);
   room_input(KEY_R);assert(room.focus==tabs[i+1]);TURNS(1,0);
   room_input(KEY_L);assert(room.focus==tabs[i]);TURNS(1,1);
  }
  FRESH(tabs[n-1],false);   /* the last place to the Quit tab and back: pages of the bar too */
  room_input(KEY_R);assert(room_quit_on && room.focus==tabs[n-1]);TURNS(1,0);
  room_input(KEY_L);assert(!room_quit_on);TURNS(1,1);
  FRESH(tabs[0],false);
  room_input(KEY_CPAD_RIGHT);assert(room.focus==tabs[1]);TURNS(1,0);
  room_input(KEY_CPAD_LEFT);assert(room.focus==tabs[0]);TURNS(1,1);
  FRESH(tabs[n-1],true);
  room_input(KEY_CPAD_UP);room_input(KEY_CPAD_DOWN);assert(room_quit_on);TURNS(0,0);
  assert(room_input(KEY_X)==E_SETTINGS && !room_quit_on && room.focus==ROOM_SETTINGS);TURNS(0,0);
  FRESH(tabs[0],false);
  assert(room_input(KEY_Y)==E_SHARE && !room_quit_on && room.focus==ROOM_SHARE);TURNS(0,0);
  FRESH(ROOM_LIBRARY,false);
  assert(room_input(KEY_A)==E_LIBRARY && room.mode==ROOM_GO);
  FRESH(ROOM_CONTINUE,false);
  assert(room_input(KEY_A)==-1 && room.place==ROOM_CONTINUE);TURNS(1,0);
  room.mode=ROOM_AT;
  assert(room_input(KEY_B)==-1);TURNS(1,1);
  FRESH(tabs[0],true);   /* from the Quit tab a tap on a place to its left turns back, and the first tap on the place that was focused only goes back */
  tab_hit=1;room_input(KEY_TOUCH);assert(!room_quit_on && room.focus==tabs[1] && room.mode==ROOM_HOME);TURNS(0,1);
  FRESH(tabs[0],true);
  tab_hit=0;room_input(KEY_TOUCH);assert(!room_quit_on && room.focus==tabs[0] && room.mode==ROOM_HOME);TURNS(0,1);
  tab_hit=-1;
  FRESH(tabs[2],false);   /* a slight tilt of the Circle Pad (vertical) moves nothing; the D-pad still steps through the Home entries */
  room_input(KEY_CPAD_DOWN);assert(room.focus==tabs[2]);TURNS(0,0);
  room_input(KEY_DDOWN);TURNS(room.focus==tabs[2]?0:1,0);
  FRESH(ROOM_CONTINUE,false);   /* the Continue save goes while the menu is shown: the focus moves on its own, silently, with no turn and no key */
  cont_ok=0;layout();
  room_input(0);assert(room.focus!=ROOM_CONTINUE);TURNS(0,0);
  have_games=cont_ok=1;layout();
 }
 room=(room_view){.file=&file,.mode=ROOM_HOME,.focus=ROOM_TOGETHER};
 room_quit_on=false;
 assert(room_input(KEY_A)==-1 && room.place==ROOM_TOGETHER);
 room.mode=ROOM_AT;
 int count;
 const ui_button_t *bar=room_actions(&count);
 assert(count==1 && bar[0].key==KEY_B);
 assert(!strcmp(bar[0].label,theme_is_room()?"Room":"Home"));
 assert(room_input(KEY_B)==-1 && room.mode==(theme_is_room()?ROOM_BACK:ROOM_HOME));
 return 0;
}
