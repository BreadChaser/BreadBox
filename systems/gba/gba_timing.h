/* GBA time follows its 16.777216 MHz clock, independently of LCD refresh.
 * Carry the fractional tick rather than rounding a frame or locking to 60 Hz. */
#ifndef GBA_TIMING_H
#define GBA_TIMING_H
#include <stdbool.h>
#include <stdint.h>
/* Keep the established fixed-rate storage and constant carry on ARM11.
 * The generic host clock supports variable ratios; GBA never changes rate. */
typedef struct {
    uint64_t next, whole;
    uint32_t remainder, fraction;
    unsigned consecutive;
} gba_clock;
static inline void gba_clock_reset(gba_clock *c, uint64_t now, uint32_t hz)
{
    uint64_t n=(uint64_t)hz*280896;
    *c=(gba_clock){.next=now,.whole=n/16777216,.remainder=n%16777216};
}
static inline bool gba_clock_skip(gba_clock *c, uint64_t now)
{
    /* At most two skipped pictures, then draw even under sustained load.
     * Never skip CPU/audio/backup work. No skip at full speed. */
    if(now>c->next+c->whole && c->consecutive<2) {c->consecutive++;return true;}
    c->consecutive=0;return false;
}
static inline bool gba_clock_advance(gba_clock *c, uint64_t now)
{
    c->next+=c->whole;c->fraction+=c->remainder;
    if(c->fraction>=16777216) {c->fraction-=16777216;c->next++;}
    /* Bound catch-up after a long SD stall; sleep/resume resets explicitly. */
    if(now>c->next+4*c->whole) {c->next=now;c->fraction=0;return true;}
    return false;
}
#include "../common/stereo_cadence.h"
#endif
