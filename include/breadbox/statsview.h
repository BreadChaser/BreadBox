#ifndef STATS_VIEW_H
#define STATS_VIEW_H
#include <stdbool.h>
#include "bottom_dim.h"   /* the idle dim of the bottom screen: PlayStation's emu.c restarts it where an alert is raised */
/* All rates describe the last wall-clock second; no core profiling is enabled. */
typedef struct {
	float fps, target, emu, max, present, wait, gpu;
	float xfer, heap, queue, gap;
	unsigned skipped, late, elapsed;
	const char *audio, *renderer;
 bool unavailable_timing; /* adapter has no host/wait/GPU/late instrumentation */
 unsigned shown, frames; /* supplied by the active adapter */
 const char *identity, *detail[5];
} statsview_sample;
void statsview_bar_side(bool right);
void statsview_context(int *fps,bool left,void (*save)(void));
bool statsview_collecting(void);
void statsview_begin(const char *title);
void statsview_release(void);   /* game launch only: frees the overlay text, statsview_begin makes it again */
void statsview_frame(void);
unsigned statsview_emulated(void);
void statsview_update(const statsview_sample *s);
bool statsview_draw_corner(void);
void statsview_draw(void);
void statsview_cycle(void);
bool statsview_touch(void);
bool statsview_redraw(int osd_frames);
#endif
