/* GPL-2.0-or-later. Detect and present one phase of alternating GBA pictures. */
#ifndef BB_GBA_ALTERNATION_H
#define BB_GBA_ALTERNATION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline bool gba_phase_locked(unsigned hold, bool mixing, bool fast_forward, bool force_stereo)
{
    return hold && !mixing && !fast_forward && !force_stereo;
}

static inline void gba_phase_prime_stereo(bool locked, unsigned mode, unsigned frame, unsigned *phase)
{
    /* If the next frame starts 30-pair stereo, retain the visible parity. */
    if (locked && mode!=30)
        *phase=frame+1;
}

static inline bool gba_phase_skip(bool locked, unsigned frame, bool skip, unsigned *count, bool *probe)
{
    *probe=false;
    if (locked && (frame&1)) {
        /* A probe renders both eyes when stereo is active, but neither is presented. */
        *probe=!skip && ((*count)++&7)<2;
        return true;
    }
    return skip;
}

/* 20 sampled rows of the last two rendered frames, each hashed as two
 * halves: a half equal two frames back but not one frame back alternates.
 * Halves, not whole rows, because a ticking clock or score shares its row
 * with steadily alternating text (Classic NES Excitebike's race: the status
 * row alternates every frame left of the timer, and everything above
 * scrolls). Quarters were tried: Mario Kart and Sonic Advance then locked
 * falsely. Only consecutive rendered frames count (hashes further apart,
 * under frameskip or while locked, make slow animation and palette cycles
 * look alternating). Unlocked, a half must alternate in four consecutive
 * checks (ABABAB) to lock: texture under motion matches by chance now and
 * then (Kirby's animated game-select menu does so three times in a row),
 * but not four times. Locked, each two-frame probe gives three checks, and
 * three in a row keep the lock. Twenty complete runs of three
 * checks without it (about 5 s locked) unlock. */
#define GBA_PHASE_TRACK(data,pitch,frames,last,before,streak,last_frame,before_frame,checks,lock_hold) \
do { \
    bool consecutive=last_frame==frames-1 && before_frame==frames-2, evidence=false; \
    for(unsigned i=0;i<20;i++) { \
        const uint32_t *row=(const uint32_t *)((const uint8_t *)data+(4+i*8)*pitch); \
        uint32_t hashes=0;unsigned streaks=0; \
        for(unsigned half=0;half<2;half++) { \
            uint32_t hash=0; \
            for(unsigned x=0;x<60;x++) hash=(hash*31)^row[half*60+x]; \
            unsigned shift=half*16, h=(hash^hash>>16)&0xffff, run=streak[i]>>(half*4)&15; \
            run=consecutive && h==(before[i]>>shift&0xffff) && h!=(last[i]>>shift&0xffff) ? (run<15?run+1:15) : 0; \
            evidence|=run>=(lock_hold?3u:4u); \
            hashes|=h<<shift;streaks|=run<<(half*4); \
        } \
        before[i]=last[i];last[i]=hashes;streak[i]=(uint8_t)streaks; \
    } \
    before_frame=last_frame;last_frame=frames; \
    checks=consecutive?checks+1:0; \
    if(evidence) lock_hold=20; \
    else if(checks>=3 && lock_hold) lock_hold--; \
} while (0)

#endif
