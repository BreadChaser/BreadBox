#pragma once
#include "bb_controls.h"
#include "ui_play_controls.h"
#include "cold_code.h"
#include "ui_words.h"

/* The same six indices feed the diagram, the panel and the virtual key masks. */
static BB_MENU_CODE void retro_touch_begin(ui_play_controls *p,const bb_controls *c,
 bool newer,bool rewind,int fps,bool blocked)
{
 static const char *const names[] BB_MENU_CONST=UI_TOUCH_NAMES;
 ui_play_layout l={.new_model=newer,.fps_mode=fps};
 for(unsigned i=newer?2:0;i<UI_PLAY_SLOTS;i++) {
  int v=bb_controls_target(c,BB_CONTROL_TOUCH+i);
  if(!v || (v==CV_RETRO_REWIND && !rewind))continue;
  l.slots[i]=(ui_play_slot){.visible=true,.label=names[v],
   .action=v==CV_RETRO_FF?PLAY_ACTION_FF_TOGGLE:v==CV_RETRO_FF_HOLD?PLAY_ACTION_FF_HOLD:
           v==CV_RETRO_REWIND?PLAY_ACTION_REWIND_HOLD:PLAY_ACTION_NONE};
 }
 ui_play_geometry(&l);
 ui_play_begin(p,&l);
 p->blocked=blocked;
}
static inline uint32_t retro_touch_key(const ui_play_controls *p)
{
 return p->active<0?0:bb_touch_bit(p->active);
}
