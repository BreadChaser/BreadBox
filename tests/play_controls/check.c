/* Production widget, adapters and storage; contact traces and retained-target policy. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ui_play_controls.h"
#include "gba_touch.h"
#include "game_palette.h"
#include "gba_settings.h"
#include "bb_controls.h"
extern bb_controls bb_active_controls;
game_palette_t g_game_palette;
input_contact_t input_contact(void) {return (input_contact_t){0};}
void ui_play_draw(ui_play_controls *p) {p->draws++;}
static void poll(ui_play_controls *p,int x,int y,bool held,bool down)
{ui_play_poll(p,(input_contact_t){x,y,held,down});}
static void widget(void)
{
 for(int newer=0;newer<2;newer++)for(int left=0;left<=newer;left++) {
  ui_play_layout l={.new_model=newer,.left=left};
  l.slots[newer?2:0].visible=l.slots[newer?3:1].visible=l.slots[4].visible=true;
  ui_play_geometry(&l);
  assert(l.slots[newer?2:0].rect.x==(newer?(left?12:208):92));
  assert(l.slots[4].rect.h==112 && l.slots[4].rect.x==(left?252:12));
  ui_play_controls p={0};ui_play_begin(&p,&l);
  assert(ui_play_redraw(&p));assert(!ui_play_redraw(&p));
  poll(&p,25,20,true,true);assert(!ui_play_take_menu(&p)); /* held menu launch */
  poll(&p,0,0,false,false);
  for(int i=0;i<600;i++) {poll(&p,0,0,false,false);assert(!ui_play_redraw(&p));}
  ui_play_rect b=l.slots[newer?2:0].rect;
  poll(&p,b.x,b.y,true,true);assert(p.active==(newer?2:0));assert(ui_play_redraw(&p));
  poll(&p,left?270:30,20,true,false);assert(p.active<0 && !ui_play_take_menu(&p));assert(ui_play_redraw(&p));
  /* Gesture owner cannot move to a neighbour or Menu. */
  b=l.slots[newer?3:1].rect;poll(&p,b.x+2,b.y+2,true,false);assert(p.active<0);
  poll(&p,0,0,false,false);
  poll(&p,left?270:30,20,true,true);assert(ui_play_take_menu(&p));assert(!ui_play_take_menu(&p));
  ui_play_reset(&p);poll(&p,b.x+2,b.y+2,true,false);assert(p.active<0);
  poll(&p,0,0,false,false);
  l.fps_mode=2;ui_play_begin(&p,&l);poll(&p,0,0,false,false);
  poll(&p,150,225,true,true);assert(ui_play_take_stats(&p) && !ui_play_take_menu(&p));
  poll(&p,150,195,true,false);assert(!ui_play_take_menu(&p));
  poll(&p,0,0,false,false);poll(&p,150,195,true,true);assert(ui_play_take_menu(&p));
  ui_play_speed(&p,true);assert(ui_play_redraw(&p));ui_play_speed(&p,true);assert(!ui_play_redraw(&p));
 }
 ui_play_layout blank={0};ui_play_controls p={0};ui_play_begin(&p,&blank);poll(&p,0,0,false,false);
 poll(&p,150,80,true,true);assert(ui_play_take_menu(&p));
 ui_play_layout stick={.stick=true};stick.slots[0].visible=true;ui_play_geometry(&stick);ui_play_begin(&p,&stick);
 poll(&p,0,0,false,false);poll(&p,200,120,true,true);poll(&p,231,120,true,false);
 assert(p.stick_x==31 && p.active<0);poll(&p,30,20,true,false);assert(!ui_play_take_menu(&p));
}
static void adapter(void)
{
 assert(control_schema_count==2);assert(!strcmp(control_schemas[0].system,"ps1") && !strcmp(control_schemas[1].system,"gba"));
 assert(control_schemas[1].describe==gba_touch_descriptor);
 control_descriptor_t found;
 assert(control_describe("gba",5,true,&found) && !strcmp(found.key,"show_fps"));

}
/* What a new touch in the empty area does under each FPS setting (a bar of Faster and Rewind is always mapped). */
static bool tap_pauses(int fps,bool newer)
{
 uint32_t keys[16]={0},ta=0,tb=0;
 gba_touch_settings.fps=fps;
 gba_touch_begin_from_input(keys,&ta,&tb,newer,true);
 gba_touch_dispatch((input_contact_t){0});
 bool menu=gba_touch_dispatch((input_contact_t){200,100,true,true})&GBA_TOUCH_MENU_EVENT;
 gba_touch_dispatch((input_contact_t){0});
 return menu;
}
static void detailed_tap(void)
{
 int *value=bb_active_controls.profile.value;
 value[BB_CONTROL_TOUCH+4]=CV_RETRO_FF;value[BB_CONTROL_TOUCH+5]=CV_RETRO_REWIND;
 for(int newer=0;newer<2;newer++) {
  assert(tap_pauses(2,newer));
  for(int i=0;i<4;i++)value[BB_CONTROL_TOUCH+i]=1;
  assert(!tap_pauses(2,newer));   /* a mapped pad owns the touch */
  for(int i=0;i<4;i++)value[BB_CONTROL_TOUCH+i]=0;
 }
 gba_touch_settings.fps=0;
}
int main(void) {widget();adapter();detailed_tap();puts("PASS: Old/New/mirror geometry, capture priority, drag-out, release block, 600 idle frames, dirty edges and neutral descriptors");}
