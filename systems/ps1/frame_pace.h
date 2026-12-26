/* Frame pacing against the LCD, not only against a clock. No platform calls: tests/ps1_frame_pace drives it.
 *
 * An NTSC PlayStation makes 59.82 pictures a second and the 3DS shows 59.83. Paced by the clock alone, the moment a
 * picture is ready slides slowly across the LCD's refresh. While the two are close, small differences between frames
 * put two pictures into one refresh (the first is lost) and none into the next, at full speed.
 * Here the game runs at the LCD's own rate (0.02% faster; the sound output already steers by up to 0.5%) and the
 * refresh is kept where this game's pictures are hardly ever ready: late enough for its slow frames, early enough
 * that a light game answers the buttons sooner. */
#ifndef PS1_FRAME_PACE_H
#define PS1_FRAME_PACE_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define PACE_HZ 268111856.0
#define PACE_REFRESH 4481136u     /* LCD refresh in system ticks: 24 clocks x 451 dots x 414 lines, same crystal */
#define PACE_BIN (PACE_REFRESH / 16)
#define PACE_BINS 48              /* a picture may be ready up to three refreshes after its frame was due */
#define PACE_SETTLE 32            /* pictures between two looks at where the refresh should be */
#define PACE_MEMORY 512           /* then the older ones count half: about the last ten seconds */

typedef struct {
	double native, out;           /* the game's own rate, and the rate handed to the frame loop */
	uint32_t due;                 /* when the frame being emulated was due */
	uint32_t step;                /* ticks from one due time to the next */
	uint32_t show;                /* the wanted refresh, in ticks after a frame is due */
	uint16_t seen[PACE_BINS], all; /* pictures by how long after their due time they were ready */
	uint16_t unpaced;             /* frames since the loop last had time to wait */
} ps1_pace;

static inline bool ps1_pace_locks(double fps)
{
	double off = fps * PACE_REFRESH / PACE_HZ - 1;
	return off > -.005 && off < .005;
}

/* It waits for the LCD, not only for its clock. Not in a 50 Hz game, in fast forward, or while a scene is too heavy to wait. */
static inline bool ps1_pace_follows(const ps1_pace *p)
{
	return ps1_pace_locks(p->native) && p->unpaced <= 8;
}

/* The loop wrote a rate of its own (start, video mode, self-check): begin again from it. */
static inline void ps1_pace_rate(ps1_pace *p, double fps)
{
	if (p->native && fps == p->out)
		return;
	memset(p, 0, sizeof(*p));
	p->native = p->out = fps;
	p->step = (uint32_t)(PACE_HZ / fps);
	p->show = PACE_REFRESH - PACE_BIN / 2;
}

/* A frame that did not wait. It was due one step after the last; after a stall the loop starts over, and so do we. */
static inline void ps1_pace_late(ps1_pace *p, uint32_t now)
{
	int32_t behind = (int32_t)(now - (p->due += p->step));
	if (behind > (int32_t)(4 * p->step) || behind < -(int32_t)p->step)
		p->due = now;
	if (p->unpaced < 100)
		p->unpaced++;
}

/* Where the refresh loses the fewest pictures. Ready in the refresh before `show` is right; earlier or later means
 * a neighbour is lost or held. One millisecond of delay weighs as much as one uneven picture in a thousand. */
static inline void ps1_pace_place(ps1_pace *p)
{
	unsigned below[PACE_BINS + 1];
	float best = 0;
	unsigned pick = 0, now = (p->show + PACE_BIN / 2) / PACE_BIN;
	below[0] = 0;
	for (unsigned i = 0; i < PACE_BINS; i++)
		below[i + 1] = below[i] + p->seen[i];
	for (unsigned i = 4; i <= 28; i++) {
		float cost = 1 - (float)(below[i] - below[i > 16 ? i - 16 : 0]) / p->all + i * .00105f;
		if (i == now)
			cost -= .004f;        /* stay unless another place is clearly better */
		if (!pick || cost < best) {
			best = cost;
			pick = i;
		}
	}
	if (pick != now)
		p->show = pick * PACE_BIN;
}

/* A picture became ready for the LCD at `ready`; its frame was due at `due`. */
static inline void ps1_pace_ready(ps1_pace *p, uint32_t due, uint32_t ready)
{
	if (!ps1_pace_follows(p))     /* no place helps */
		return;
	uint32_t bin = (ready - due + PACE_BIN / 2) / PACE_BIN;   /* half a bin of margin before the refresh */
	if (p->all >= PACE_MEMORY) {
		p->all = 0;
		for (unsigned i = 0; i < PACE_BINS; i++)
			p->all += p->seen[i] /= 2;
	}
	if (bin < PACE_BINS) {
		p->seen[bin]++;
		p->all++;
	}
	if (p->all && p->all % PACE_SETTLE == 0)
		ps1_pace_place(p);
}

/* The loop is about to sleep until `due`. `refresh` is the last one, 0 when none is known: then the clock paces. Returns the rate for the frames after it:
 * the LCD's own, at most 0.4% off while the refresh moves to its place (the sound cannot run dry on that). */
static inline double ps1_pace_sleep(ps1_pace *p, uint32_t due, uint32_t refresh)
{
	p->due = due;
	p->unpaced = 0;
	if (!refresh || !ps1_pace_locks(p->native)) {
		p->step = (uint32_t)(PACE_HZ / p->native);
		return p->out = p->native;
	}
	const int32_t whole = PACE_REFRESH, limit = PACE_REFRESH / 250;
	int32_t off = (int32_t)((due + p->show - refresh) % PACE_REFRESH);
	if (off > whole / 2)
		off -= whole;
	off /= 16;
	if (off > limit) off = limit;
	if (off < -limit) off = -limit;
	p->step = (uint32_t)(whole - off);
	return p->out = PACE_HZ / p->step;
}
#endif
