/* The "Preparing" figure of a GBA launch, from the cartridge check to the last bookkeeping write, on one scale.
 * It never goes back, and only the last step (the owner choice done, right before the core starts) draws 100%. */
#include "bb_timing.h"
#include "gba_saveid.h"
#include <stdint.h>
#ifdef __3DS__
#include <3ds.h>
#include "cold_code.h"
#include "bb_loading.h"
BB_MENU_OBJECT;
#endif

static bool (*draw)(unsigned, unsigned);
static unsigned shown;
static bool extracted, quiet;

#if defined(BB_MOVE_TIMING) && BB_MOVE_TIMING
/* Linked in measurement builds only: the folder module is built with BB_MOVE_TIMING when the app has this symbol. */
__attribute__((noinline)) void bb_move_timing_on(void) { __asm__ volatile(""); }
#endif

void gba_launch_progress_begin(bool (*to)(unsigned, unsigned))
{
#if defined(BB_MOVE_TIMING) && BB_MOVE_TIMING
    bb_move_timing_on();
#endif
    draw = to;
    shown = 0;
    extracted = quiet = false;
}

/* A launch with nothing to check (a cartridge known from its hint): its steps draw nothing, as before the figure
 * covered them, until a peer check or a copy of old saves shows the card; from then on every step draws. */
void gba_launch_progress_quiet(void)
{
    quiet = true;
}

/* A question was asked (gba_saveid_finish_launch): the card was up for it, so every step after it draws and answers
 * Close/HOME, warm launch or not; a Close answered inside the question stops the launch at the next step. */
void gba_launch_progress_asked(void)
{
    quiet = false;
}

void gba_launch_progress_end(void)
{
    draw = NULL;
}

/* Draws `at` (or what was already shown, if more) and answers Close/HOME: false stops the launch. */
static bool show(unsigned at, bool step)
{
    BB_TIMING("gba launch step %u\n", at);
    if (!draw) return true;
    if (quiet && step) {
#ifdef __3DS__
        if (aptShouldClose()) return false;   /* the app is closing: stop, as a drawn step would (no APT work here) */
#endif
        if (at >= GBA_STEP_DONE) draw = NULL;
        return true;
    }
    quiet = false;
    if (at < shown) at = shown;
    if (at > GBA_STEP_DONE) at = GBA_STEP_DONE;
    shown = at;
    bool (*to)(unsigned, unsigned) = draw;
    if (at == GBA_STEP_DONE) draw = NULL;   /* the last picture: nothing is drawn after it */
#ifdef __3DS__
    /* The legacy callback is pinned. Keep its APT boundary, but never
     * restart the scale after a preflight hash or a save question. */
    if (bb_loading_active()) {
        if (!aptMainLoop()) return false;
        unsigned mark = at <= GBA_STEP_CHECKED ? 170 + at * 150 / GBA_STEP_CHECKED
                         : 320 + (at - GBA_STEP_CHECKED) * 200 / (GBA_STEP_DONE - GBA_STEP_CHECKED);
        bb_loading_report(mark, at < GBA_STEP_CHECKED ? 320 : 520, at < GBA_STEP_CHECKED ? 1370 : 2570, false);
        return true;
    }
#endif
    return to(at, GBA_STEP_DONE);
}

static unsigned within(unsigned low, unsigned high, unsigned done, unsigned total)
{
    if (!total) return low;
    if (done > total) done = total;
    return low + (unsigned)((uint64_t)(high - low) * done / total);
}

bool gba_launch_progress_extract(unsigned done, unsigned total)
{
    extracted = true;
    return show(within(0, GBA_STEP_EXTRACTED, done, total), false);
}

bool gba_launch_progress_check(unsigned done, unsigned total)
{
    return show(within(extracted ? GBA_STEP_EXTRACTED : 0, GBA_STEP_CHECKED, done, total), false);
}

bool gba_launch_progress_peers(unsigned done, unsigned total)
{
    return show(within(GBA_STEP_FOLDERS, GBA_STEP_CLAIMS, done, total), false);
}

bool gba_launch_progress_copy(unsigned done, unsigned total)
{
    return show(within(GBA_STEP_PLAN, GBA_STEP_COPIED, done, total), false);
}

bool gba_launch_step(unsigned at)
{
    return show(at, true);
}
