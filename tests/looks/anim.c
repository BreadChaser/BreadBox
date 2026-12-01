// The looks' animation time scale (look_theme.c's anim_scale) through the page turn's model, as page_turn.c decides:
// PSX3D takes no turn frames when a sub menu opens or closes; Room and Simple turn as designed.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "ui.h"
#include "theme.h"
#include "page_turn.h"
psx3d_config g_cfg;
#include "../../app/ui/theme.c"
#include "../../app/ui/look_theme.c"

/* Frames that draw a turn while a sub menu opens and then closes again, at 60 frames a second. */
static int turn_frames(void)
{
 page_turn_state s;
 memset(&s,0,sizeof(s));
 int frames=0;
 for(int dir=1;dir>=-1;dir-=2) {
  if(page_turn_style_for(0,theme_anim_scale())==PAGE_TURN_OFF)continue;   /* page_turn.c: the turn is off, the frame is the plain present */
  page_turn_start(&s,dir);
  for(int f=0;f<120;f++)
   if(page_turn_frame(&s,page_turn_scaled_dt(1.0f/60,theme_anim_scale())))frames++;
  assert(!page_turn_busy(&s));
 }
 return frames;
}

int main(void)
{
 /* every build turns pages where the look animates (2026-11-25: the owner's preview was built without the old
  * BB_PAGE_TURN flag and never curled); a pageturn= switch still forces a style for tests */
 theme_select_look(BB_LOOK_ROOM);
 assert(page_turn_style_for(0, theme_anim_scale()) == PAGE_TURN_CURL);
 assert(page_turn_style_for(PAGE_TURN_STYLES + 1, theme_anim_scale()) == PAGE_TURN_CURL);
 assert(page_turn_style_for(PAGE_TURN_OFF + 1, theme_anim_scale()) == PAGE_TURN_OFF);
 theme_select_look(BB_LOOK_SIMPLE);
 assert(page_turn_style_for(0, theme_anim_scale()) == PAGE_TURN_CURL);
 theme_select_look(BB_LOOK_PSX3D);
 assert(page_turn_style_for(0, theme_anim_scale()) == PAGE_TURN_OFF);
 theme_select_look(BB_LOOK_PSX3D);
 assert(theme_look()==BB_LOOK_PSX3D && theme_anim_scale()==0);
 assert(turn_frames()==0);
 theme_select_look(BB_LOOK_ROOM);
 int room=turn_frames();
 assert(theme_anim_scale()==1 && room>=20);   /* about 16 forward + 12 back */
 theme_select_look(BB_LOOK_SIMPLE);
 assert(theme_anim_scale()==1 && turn_frames()==room);
 /* the scale multiplies the turn's time: half the scale, half the frames (0: none) */
 page_turn_state s;
 memset(&s,0,sizeof(s));
 page_turn_start(&s,1);
 int half=0;
 while(page_turn_frame(&s,page_turn_scaled_dt(1.0f/60,.5f)))half++;
 assert(half>=7 && half<=9);
 printf("look animation scale: PSX3D 0 turn frames, Room and Simple %d, half scale %d forward (16 at 1)\n",room,half);
 return 0;
}
