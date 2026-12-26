#pragma once
#include "ui_play_controls.h"
/* Keep the FPS offset read by the pinned runner. */
typedef struct { int binding[4],reserved,fps; } gba_touch_config;
extern gba_touch_config gba_touch_settings;
#define GBA_TOUCH_BITS ((15u<<16)|(3u<<21))
static inline uint32_t gba_touch_bit(unsigned slot) {return 1u<<(16+slot+(slot>=4));}
void gba_touch_begin(uint32_t keys[16],uint32_t *turbo_a,uint32_t *turbo_b,bool new_model,bool rewind);
void gba_touch_begin_from_input(uint32_t keys[16],uint32_t *turbo_a,uint32_t *turbo_b,bool new_model,bool rewind);
void gba_touch_reset(void);
enum { GBA_TOUCH_MENU_EVENT=1, GBA_TOUCH_STATS_EVENT=2, GBA_TOUCH_DIRTY_EVENT=4,
 GBA_TOUCH_TOGGLE_EVENT=8, GBA_TOUCH_HOLD_EVENT=16, GBA_TOUCH_REWIND_EVENT=32,
 GBA_TOUCH_SPEED_EVENT=64 };
extern unsigned gba_touch_pending;
unsigned gba_touch_dispatch(input_contact_t touch);
static inline unsigned gba_touch_step(input_contact_t touch)
{ return !touch.held && !gba_touch_pending?0:gba_touch_dispatch(touch); }
uint32_t gba_touch_keys(void);
uint32_t gba_touch_sample(uint32_t *down);

void gba_touch_draw(void);
void gba_touch_lit(bool ff);
bool gba_touch_descriptor(unsigned field,bool new_model,control_descriptor_t *out);
void gba_touch_fps_save_global(void);
bool gba_touch_intro(void);
void gba_touch_intro_shown(void);
void gba_touch_setting_set(unsigned field,int value);
void gba_touch_setting_clear(unsigned field);
