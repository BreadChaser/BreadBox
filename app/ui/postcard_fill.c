/* One postcard's reads on a thread of its own (postcard_fill.h). A card's time on a postcard board is its
 * reads: each stat or open of a name scans the whole states folder on the SD card, about 0.3 s a card on a full
 * folder, so a board that read a card per frame drew a few frames a second while it filled. The reader goes
 * where the save service's thread goes (main.c bb_later_place): the New 3DS's third core, or below the menu
 * on the Old 3DS's first, which runs it while the menu waits for the screen. No thread: the read is done here,
 * as before. The guard's APT hook is the newest while a board is open, so libctru runs it before the save
 * barriers and the systems' own suspend work: a read in flight finishes (its files closed) first. */
#include "postcard_fill.h"
#include "bb_save.h"
#include <3ds.h>
#ifdef __3DS__
#include "app_main.h"
#include "cold_code.h"
BB_MENU_OBJECT;
#else
#include "writer_sdk.h"
static bool g_new3ds;
#endif
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
#include "bb_platform.h"
#include "safefile.h"
#endif

static void fill_main(void *arg)
{
	pc_fill_job *job = arg;
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
	safe_track_job(SAFE_WRITER_POSTCARD,true);
#endif
	job->read(job);
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
	safe_track_job(SAFE_WRITER_POSTCARD,false);
#endif
	__atomic_store_n(&job->finished, 1, __ATOMIC_RELEASE);
}

void pc_fill_start(pc_fill_job *job, int card, void (*read)(pc_fill_job *job))
{
	job->card = card;
	job->read = read;
	job->finished = 0;
	job->thread = threadCreate(fill_main, job, 32 * 1024, g_new3ds ? 0x30 : 0x31, g_new3ds ? 2 : 0, false);
	if (!job->thread)
		fill_main(job);
}

static void fill_join(pc_fill_job *job)
{
	if (!job->thread)
		return;
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
	bb_platform_join_save((Thread)job->thread);
#else
	threadJoin((Thread)job->thread,U64_MAX);
#endif
	threadFree((Thread)job->thread);
	job->thread = 0;
}

bool pc_fill_done(pc_fill_job *job)
{
	if (job->card < 0)
		return true;
	if (!__atomic_load_n(&job->finished, __ATOMIC_ACQUIRE))
		return false;
	fill_join(job);
	return true;
}

void pc_fill_wait(pc_fill_job *job)
{
	if (job->card >= 0)
		fill_join(job);
}

static aptHookCookie guard_cookie;
static pc_fill_job *guarded;
static void guard_apt(APT_HookType hook, void *unused)
{
	(void)unused;
	if (!guarded || (hook != APTHOOK_ONSUSPEND && hook != APTHOOK_ONSLEEP && hook != APTHOOK_ONEXIT))
		return;
	pc_fill_wait(guarded);
	if (guarded->toss_state) {
		int state = __atomic_load_n(guarded->toss_state, __ATOMIC_ACQUIRE);
		/* A system's APT hook can save or trim history immediately after
		 * this one, so it must have exclusive access to those files. */
		if (state == BB_LATER_QUEUED || state == BB_LATER_READING)
			bb_save_settle();
	}
	guarded->suspended++;
}

void pc_fill_guard(pc_fill_job *job)
{
	job->suspended = 0;
	guarded = job;
	aptHook(&guard_cookie, guard_apt, NULL);
}

void pc_fill_unguard(void)
{
	if (!guarded)
		return;
	aptUnhook(&guard_cookie);
	guarded = 0;
}
