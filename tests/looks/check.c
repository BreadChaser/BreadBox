// Execute both list palettes through the production composition and hit testing.
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <citro2d.h>
#include "app_config.h"
#include "cover_wait.h"
#include "ui.h"
#include "ui_list.h"
#include "ui_style.h"
#include "paint.h"
psx3d_config g_cfg;
void ui_trace_viewport(int first,int count){(void)first;(void)count;}
void ui_trace_target(int id,int x,int y,int w,int h){(void)id;(void)x;(void)y;(void)w;(void)h;}
#include "../../app/ui/theme.c"
#include "../../app/ui/look_theme.c"
#include "../../app/ui/home_model.c"
#include "../../app/ui/list_look.c"
#include "../../app/ui/library_actions.c"
static unsigned hit_hash;
static void hit_record(int action){hit_hash=(hit_hash^(unsigned)(action+1))*16777619u;}
static void home_checks(void)
{
 for(int available=0;available<2;available++) {
  bb_home_picture h={.have_continue=available,.title="Game",.continue_title="Game"};
  int n=bb_home_count(available);ndrawn=0;list_look_home_bottom(&h);
  for(int i=0;i<n;i++) {
   const bb_home_place *p=bb_home_at(i,available);ndrawn=0;list_look_home_bottom(&h);assert(saw(p->name));
   if(p->place>=0) {
    int sequence[ROOM_PLACES],count=bb_home_room_places(sequence,ROOM_PLACES,available),at=0;
    while(at<count && sequence[at]!=p->place)at++;
    assert(at<count);
    assert(bb_home_neighbor(p->place,1,available)==(at+1<count?sequence[at+1]:-1));
    assert(bb_home_neighbor(p->place,-1,available)==(at?sequence[at-1]:-1));
   }
   bool found=false;
   for(int y=0;y<UI_SCREEN_HEIGHT;y++)for(int x=0;x<320;x++){int hit=list_look_home_hit(&h,x,y);hit_record(hit);if(hit==p->action)found=true;}
   assert(found);
   h.action=p->action;ndrawn=0;check_top=true;list_look_home_top(&h);check_top=false;assert(saw(h.title));
  }
 }
}
static void library_checks(void)
{
 shelf_box boxes[12]={0};shelf_row row={.name="PlayStation",.n=12,.box=boxes};
 for(int i=0;i<12;i++){snprintf(boxes[i].title,sizeof(boxes[i].title),"Game %d",i);boxes[i].cover=100+i;}
 boxes[8].discs=3;boxes[8].fav=true;
 shelf_view v={.rows=&row,.nrows=1};
 ui_button_t actions[BB_LIBRARY_ACTIONS];
 assert(bb_library_actions(BB_LIBRARY_SYSTEMS,false,NULL,actions,BB_LIBRARY_ACTIONS)==BB_LIBRARY_ACTIONS);
 ndrawn=0;list_look_library_bottom(&v,actions,4);assert(saw(row.name));
 v.level=SHELF_ONE;
 assert(bb_library_actions(BB_LIBRARY_GAMES,true,NULL,actions,BB_LIBRARY_ACTIONS)==BB_LIBRARY_ACTIONS);
 assert(!strcmp(actions[0].label,"Back"));
 for(int sort=0;sort<SHELF_SORTS;sort++)for(int selected=0;selected<12;selected++) {
  v.sort=sort;v.sel[0]=selected;ndrawn=0;list_look_library_bottom(&v,actions,4);
  assert(saw(boxes[selected].title));
  ncover_ids=0;check_top=true;list_look_library_top(&v);check_top=false;
  int at=0;
  assert(cover_ids[at++]==100+selected);
  if(selected)assert(cover_ids[at++]==99+selected);
  if(selected<11)assert(cover_ids[at++]==101+selected);
  assert(cover_ids[at++]==100+selected && ncover_ids==at);
  for(int i=0;i<4;i++)assert(saw(actions[i].label));
  if(selected==8)assert(saw("★ 3  >"));
  bool found=false;for(int y=UI_LIST_TOP;y<BAR_TOP;y++){int hit=list_look_library_hit(&v,50,y);hit_record(hit);if(hit==selected)found=true;}
  assert(found);
 }
 v.notice="Most played first";ndrawn=0;list_look_library_bottom(&v,actions,4);
 assert(drawn_rows==UI_LIST_ROWS-2 && saw(boxes[11].title) && saw(v.notice));
 assert(list_look_library_hit(&v,50,UI_LOOK_NOTICE_Y)==-1);
 v.t=UI_LOOK_NOTICE_TIME;ndrawn=0;list_look_library_bottom(&v,actions,4);
 assert(drawn_rows==UI_LIST_ROWS-1 && !saw(v.notice));v.notice=NULL;
 /* A to Z: the letters' own full-width row under "All games": all 27, G's cell goes to its first game, a letter
    without games goes nowhere and the row never touches the list; another order has no letters' row. */
 v.sort=SHELF_SORT_AZ;v.sel[0]=5;ndrawn=0;list_look_library_bottom(&v,actions,4);
 assert(saw("All games") && saw("#") && saw("A") && saw("G") && saw("Z") && drawn_rows==UI_LIST_ROWS-2);
 float cell=UI_LOOK_LIST_W/(float)BB_LETTERS;
 int letters_y=UI_LIST_TOP+UI_LIST_ROW+4;
 assert(list_look_library_hit(&v,(int)(UI_LOOK_LIST_X+cell*7.5f),letters_y)==0);
 assert(list_look_library_hit(&v,(int)(UI_LOOK_LIST_X+cell*1.5f),letters_y)==LETTER_STRIP_EMPTY);
 assert(list_look_library_hit(&v,50,UI_LIST_TOP+4)==LETTER_STRIP_EMPTY);
 assert(list_look_library_hit(&v,50,UI_LIST_TOP+UI_LIST_ROW*2+4)==0);
 v.sort=SHELF_SORT_RECENT;ndrawn=0;list_look_library_bottom(&v,actions,4);assert(!saw("G") && drawn_rows==UI_LIST_ROWS-1);
 assert(list_look_library_hit(&v,(int)(UI_LOOK_LIST_X+cell*7.5f),letters_y)==0);v.sort=SHELF_SORT_AZ;v.sel[0]=11;
 /* The list's own bar: A plays the chosen game and X is its Options; no box is taken out, so no game page. */
 assert(bb_library_actions(BB_LIBRARY_LIST,true,NULL,actions,BB_LIBRARY_ACTIONS)==BB_LIBRARY_ACTIONS);
 assert(actions[0].key==KEY_B && !strcmp(actions[0].label,"Back") && actions[1].key==KEY_Y && actions[1].on);
 assert(actions[2].key==KEY_X && !strcmp(actions[2].label,"Options") && actions[3].key==KEY_A && !strcmp(actions[3].label,"Play"));
 assert(!bb_library_actions(BB_LIBRARY_LIST+1,true,NULL,actions,BB_LIBRARY_ACTIONS));
 assert(list_look_library_in_rows(&v,UI_LIST_TOP+UI_LIST_ROW*2+4) && !list_look_library_in_rows(&v,letters_y) && !list_look_library_in_rows(&v,UI_LIST_TOP+4));
 ndrawn=0;list_look_library_bottom(&v,actions,4);assert(saw("Play") && saw("Options") && saw(boxes[11].title));
 /* Both looks draw the same three dots for the selection. Ready art and an
    idle placeholder do not have dots. Neighbor placeholders stay quiet. */
 v.sel[0] = 5;
 for (cover_phase = 0; cover_phase <= COVER_WAIT_STEPS; cover_phase++) {
  cover_dots = cover_holes = 0;
  list_look_library_top(&v);
  assert(cover_dots == (cover_phase ? COVER_WAIT_DOTS : 0));
  assert(cover_holes == (cover_phase ? COVER_WAIT_STEPS - cover_phase : 0));
 }
 cover_phase = 1;
 cover_dots = cover_holes = 0;
 cover_cached = true;
 list_look_library_top(&v);
 assert(!cover_dots && !cover_holes);
 cover_cached = false;
 cover_phase = 0;
 v.level=SHELF_ALL;row.n=1;v.sel[0]=0;ndrawn=0;list_look_library_top(&v);assert(saw("1 game"));
 row.n=0;ndrawn=0;list_look_library_top(&v);assert(saw("0 games"));
}
static void geometry_checks(void)
{
 static float expected[8192][5];int count=0;unsigned expected_hits=0;
 scene_refused=true;   /* compare the shared Collection components over their fallback backdrop */
 for(int look=BB_LOOK_PSX3D;look<=BB_LOOK_SIMPLE;look++) {
  theme_select_look(look);geometry_n=0;geometry_on=true;hit_hash=2166136261u;
  library_checks();geometry_on=false;
  if(look==BB_LOOK_PSX3D){count=geometry_n;expected_hits=hit_hash;memcpy(expected,geometry,sizeof(expected));}
  else {assert(expected_hits==hit_hash);assert(count==geometry_n);for(int i=0;i<count;i++)for(int k=0;k<5;k++)if(expected[i][k]!=geometry[i][k]){fprintf(stderr,"rectangle %d coordinate %d differs\n",i,k);assert(0);}}
 }
 printf("PASS: identical PSX3D/Simple geometry (%d rectangles), rows, footer slots and every logical touch target\n",count);
}
/* The vertical list has full-width, separate touch rows. Only the grid moves sideways. */
static void home_layout_checks(void)
{
 for (int look = BB_LOOK_PSX3D; look <= BB_LOOK_SIMPLE; look++) {
  theme_select_look(look);
  for (int available = 0; available < 2; available++) {
   bb_home_picture h = {.have_continue = available};
   int previous_bottom = 0;
   for (int i = 0; i < bb_home_count(available); i++) {
    int r[4];
    list_look_home_bounds(&h, i, r);
    h.action = bb_home_at(i, available)->action;
    assert(list_look_home_hit(&h, r[0] + r[2] / 2, r[1] + r[3] / 2) == h.action);
    if (look == BB_LOOK_PSX3D) {
     assert(r[0] == UI_LOOK_TILE_X && r[2] == UI_LOOK_TILE_W && r[3] >= 32);
     assert(r[1] >= previous_bottom + UI_LOOK_HOME_ROW_GAP && r[1] + r[3] <= UI_SCREEN_HEIGHT);
     assert(list_look_home_move(&h, LIST_LEFT) == -1 && list_look_home_move(&h, LIST_RIGHT) == -1);
     if (i) assert(list_look_home_hit(&h, r[0] + r[2] / 2, r[1] - 1) == -1);   /* the gap above belongs to no row */
     assert(list_look_home_hit(&h, r[0] + r[2] - 1, r[1] + r[3] - 1) == h.action);   /* the whole row width is touchable */
     previous_bottom = r[1] + r[3];
    } else {
     int cell = i - (available ? 2 : 1);
     int left = cell >= 0 && cell % 2 ? bb_home_at(i - 1, available)->action : -1;
     int right = cell >= 0 && !(cell % 2) ? bb_home_at(i + 1, available)->action : -1;
     assert(list_look_home_move(&h, LIST_LEFT) == left);
     assert(list_look_home_move(&h, LIST_RIGHT) == right);
    }
   }
  }
 }
 puts("PASS: PSX3D Home has full-width touch rows; Simple Home has two side-by-side pairs");
}
/* PSX3D's top screen is its moving scene; Simple, both bottom screens and a scene without memory get the plain page. */
static void backdrop_checks(void)
{
 theme_select_look(BB_LOOK_PSX3D);
 int before=scene_draws;list_look_backdrop(false);assert(scene_draws==before+1);
 list_look_backdrop(true);assert(scene_draws==before+1);
 geometry_n=0;geometry_on=true;scene_refused=true;list_look_backdrop(false);assert(scene_draws==before+2);scene_refused=false;
 geometry_on=false;assert(geometry_n==1 && geometry[0][0]==0 && geometry[0][1]==0 && geometry[0][3]==UI_TOP_SCREEN_WIDTH && geometry[0][4]==UI_SCREEN_HEIGHT);   /* the plain page, whole screen */
 theme_select_look(BB_LOOK_SIMPLE);list_look_backdrop(false);list_look_backdrop(true);assert(scene_draws==before+2);
 int released=scene_releases;list_look_release();assert(scene_releases==released+1);
 puts("PASS: PSX3D draws its moving scene on top only, falls back to the plain page, and releases it with the menu");
}
/* PSX3D shows its own pictures of Together, Settings and Share (PSX3D v0.5.2's); Simple the shared icons. */
static void picture_checks(void)
{
 bb_home_picture h={.have_continue=false,.title="Game",.continue_title="Game"};
 theme_select_look(BB_LOOK_PSX3D);place_pictures=0;list_look_home_bottom(&h);assert(place_pictures==3);
 place_pictures=0;h.action=E_SETTINGS;list_look_home_top(&h);assert(place_pictures==1);
 place_pictures=0;h.action=E_QUIT;list_look_home_top(&h);assert(place_pictures==0);
 theme_select_look(BB_LOOK_SIMPLE);place_pictures=0;h.action=E_SETTINGS;list_look_home_bottom(&h);list_look_home_top(&h);assert(place_pictures==0);
 puts("PASS: PSX3D draws its own place pictures, Simple the shared icons");
}
int main(void)
{
 backdrop_checks();picture_checks();
 home_layout_checks();
 geometry_checks();scene_refused=false;
 for(int look=BB_LOOK_PSX3D;look<BB_LOOK_COUNT;look++) {
  theme_select_look(look);home_checks();library_checks();
  printf("PASS: %s draws and selects every shared place, game, group and action\n",theme_look_get(look)->name);
 }
}
