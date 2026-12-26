#pragma once
#include <stdint.h>
#include <stdbool.h>

/* The picker uses these IDs on both systems. The retro profile stores compact
 * consecutive indices and keeps the original Turbo A/B values (11 and 12). */
/* Game IDs are libretro joypad IDs 0..15. PS stores these IDs directly,
 * including the established speed IDs. Keep legacy PS Turbo 19/20 readable.
 * Retro profiles retain 0..22, then append Pause and speed. Neither
 * CV_DEFAULT nor CV_DISABLED is ever persisted. No file version change. */
enum { CV_DEFAULT=-3, CV_NONE=-1, CV_FF=16, CV_FF_HOLD=17, CV_REWIND=18, CV_PAUSE=83 };
enum { CV_RETRO_PAUSE=23, CV_RETRO_FF=24, CV_RETRO_FF_HOLD=25, CV_RETRO_REWIND=26,
       CV_RETRO_X=27, CV_RETRO_Y=28, CV_RETRO_TURBO_X=29, CV_RETRO_TURBO_Y=30 };
enum { CV_TURBO=64, CV_SAVE=80, CV_LOAD=81, CV_DISABLED=82 };
static inline bool cv_turbo(int id) {return id>=CV_TURBO && id<CV_SAVE;}
static inline bool cv_state(int id) {return id==CV_SAVE || id==CV_LOAD;}
static inline int cv_base(int id) {return cv_turbo(id)?id-CV_TURBO:id;}

/* A complete speed pair owns both keys until it breaks. Leave the pair
 * intact for runners that poll speed after remapping (GB and NES). */
static inline uint32_t control_speed_keys(uint32_t held,uint32_t ff,uint32_t rewind)
{
 return ((held&ff)==ff?ff:0) | ((held&rewind)==rewind?rewind:0);
}

typedef struct { uint32_t key, start; unsigned command; } control_hold;
/* A command needs its own down edge. A held key cannot retrigger, including
 * on return from Pause. Changing keys cannot transfer elapsed time. */
static inline unsigned control_hold_poll(control_hold *h,uint32_t keys,uint32_t down,
                                          uint32_t save,uint32_t load,uint32_t ms)
{
 if(!(keys&h->key)) {
  uint32_t pressed=keys&down&(save|load);
  h->key=pressed & (0u-pressed);
  h->start=ms;
  h->command=!h->key?0:(save&h->key)?2:4;
 }
 if(!h->command || ms-h->start<500)return 0;
 unsigned action=h->command;
 h->command=0;
 return action;
}

typedef struct { bool toggle, hold, rewind; } control_speed;
extern control_speed control_mapped_speed;
