#include "covers_internal.h"
#include "cold_code.h"
#ifdef __3DS__
BB_MENU_OBJECT;
#endif

/* Every job a lane can do, with its class. While a covered shelf return waits (priming), a lane runs only what the
 * reveal waits for, in this order: the returning shelf's file, its system mark from the card, its visible spines'
 * logos from the card, a visible spine's one small cover for its colour, the card listing (which spines have no logo
 * file). Everything else is background: none of it while a return waits (nor, besides that, while the small
 * covers are read in one run: their 8 KB blocks are not interleaved with other jobs' buffers). One table, one
 * predicate: lane_claim and lane_idle ask covers_job_allowed for every job; no pick function has a copy of it. */
const u8 covers_job_class[JOB_COUNT] = {
	[JOB_CARD_LIST] = JOB_REVEAL, [JOB_SHELF_READ] = JOB_REVEAL, [JOB_MARK_CARD] = JOB_REVEAL,
	[JOB_SPINE_CARD] = JOB_REVEAL, [JOB_COLOR_ONE] = JOB_REVEAL,
	[JOB_SHELF_WRITE] = JOB_BACKGROUND, [JOB_SMALL_COVERS] = JOB_BACKGROUND, [JOB_COVER] = JOB_BACKGROUND,
	[JOB_MARK_NET] = JOB_BACKGROUND, [JOB_STATE_FLUSH] = JOB_BACKGROUND, [JOB_SPINE_NET] = JOB_BACKGROUND,
	[JOB_FILL] = JOB_BACKGROUND, [JOB_DATA_PACK] = JOB_BACKGROUND, [JOB_STORAGE_MIGRATE] = JOB_BACKGROUND, [JOB_SMALL_IDLE] = JOB_BACKGROUND,
	[JOB_LANE_CLOSE] = JOB_BACKGROUND,
};

BB_MENU_CODE bool covers_job_allowed(cover_job job)
{
	if (covers_quit || covers_paused || job <= JOB_NONE || job >= JOB_COUNT) return false;
	if (covers_job_class[job] == JOB_REVEAL) return true;
	return covers_job_class[job] == JOB_BACKGROUND && !__atomic_load_n(&covers_core->priming, __ATOMIC_ACQUIRE) &&
	       !covers_thumbs_loading;
}
