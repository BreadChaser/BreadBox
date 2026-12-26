/* Save Slots on the launch route: the registered slot engine and the launch's own request (bb_progress_owner.h).
 * Folder-module code (resident, outside the app's gap-packed menu code); the app reaches it through the folder
 * exports. The route (bb_progress_owner.c) calls bbp_bind_launch_slot for a launch that keeps the game's reservation,
 * and bbp_slot_recover for a slot-managed folder. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)   /* app: the module's copy */
#include "bb_folders_shared.h"
#include "bb_move.h"
#include "bbfs.h"
#include "cold_code.h"
#include "question_text.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef BB_RESIDENT_MODULE_BUILD
#pragma GCC optimize("Oz")
#include "bb_folders_shim.h"
#define slot_log(...) log_printf(__VA_ARGS__)
#else
void log_printf(const char *format, ...) __attribute__((weak));
#define slot_log(...) do { if (log_printf) log_printf(__VA_ARGS__); } while (0)
#endif
_Static_assert(BBP_LAUNCH_SHOWN == 0x10u && BBP_LAUNCH_CARD == 0x20u, "r15_screens.h HOME_LAUNCH_SET, shelf.h");
static const bbp_slot_ops *slot_ops BB_LATE_BSS;
void bbp_set_slot_ops(const bbp_slot_ops *ops) { slot_ops = ops && ops->recover ? ops : NULL; }

/* One launch at a time (start_game, menu thread): the slot it asks for (0: the Active slot), the slot Home showed
 * (shown), whether the owner route met a slot folder (managed) and the slot the pre-launch verified for it (number 0:
 * the implicit Slot 1). */
/* One owner's look in an ambiguous launch: on the heap, only for such a launch (any number of owners). */
typedef struct { char *folder; int result; unsigned number; uint32_t generation; } launch_owner;
typedef struct {
	bool armed, card, work, verified, owner_issue;
	uint32_t managed;   /* lease that encountered a slot folder, including outside an armed launch */
	unsigned slot, shown, number;
	uint32_t generation;
	char folder[BBG_PATH];
	/* An adapter whose owner is known only after loading (a PlayStation file whose save name another game of the same
	 * file name shares, decided by the disc's serial) looks at each owner it can be: each one's answer is kept by its
	 * folder, and the route binds the one the confirmed owner reaches (bbp_bind_launch_slot), never another. */
	bool candidates, lost;   /* lost: an owner's look could not be kept (no memory): no unkept owner is bound */
	unsigned ncand, capcand;
	launch_owner *cand;
} launch_request;
static launch_request launch_now BB_LATE_BSS;

static void owners_free(launch_request *l)
{
	for (unsigned i = 0; i < l->ncand; i++) free(l->cand[i].folder);
	free(l->cand);
}

void bbp_launch_begin(unsigned slot)
{
	owners_free(&launch_now);
	bool home = slot & BBP_LAUNCH_SHOWN;
	if ((slot & 0xFu) > BBP_PLAYTHROUGH_COUNT) slot &= ~0xFu;
	bool card = slot & BBP_LAUNCH_CARD;
	slot &= 0xFu;
	launch_now = (launch_request){.armed = true, .card = card, .slot = home ? 0 : slot,
		.shown = home ? slot : 0};
}

bool bbp_launch_armed(void) { return launch_now.armed; }

void bbp_launch_note_owner_issue(void)
{
#if defined(__3DS__) || (defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__))
	if (bbm_thread_id() != 1) return;   /* only the thread that owns the launch request */
#endif
	if (launch_now.armed) launch_now.owner_issue = true;
}

const char *bbp_launch_owner_warning(void)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	return launch_now.owner_issue ? mod_folder_io->bbp_unknown_owner_message() : NULL;
#else
	return launch_now.owner_issue ? Q_SAVE_OWNER_UNKNOWN : NULL;
#endif
}

/* A launch looks at the slots of a slot folder only. Two listings (the system folder for this game's "[tag]", then
 * that folder for the slot engine's files) skip the owner visit and its look for every other game; a miss is safe
 * (the route refuses a slot folder it was not told about), and an unreadable listing looks. */
typedef struct { const char *tag; bool slots, work; char path[BBG_PATH]; size_t base; } slot_probe;
static bool slot_file(const char *name, bool is_dir, void *context)
{
	(void)is_dir;
	slot_probe *p = context;
	bool work = !strncmp(name, BBP_SLOT_JOURNAL, sizeof(BBP_SLOT_JOURNAL) - 1) ||   /* a journal, or a Slots.ini stage */
		!strncmp(name, BBP_SLOT_MANIFEST_NAME ".", sizeof(BBP_SLOT_MANIFEST_NAME));
	p->work = p->work || work;
	p->slots = p->slots || work || bbfs_name_eq(p->path, name, BBP_SLOT_MANAGED) ||
		bbfs_name_eq(p->path, name, BBP_SLOT_MANIFEST_NAME);
	return true;   /* the whole folder: a journal may follow the other files */
}
static bool tagged_folder(const char *name, bool is_dir, void *context)
{
	slot_probe *p = context;
	size_t n = strlen(name), length = strlen(p->tag);
	if (!is_dir || n < length + 2 || name[n - 1] != ']' || name[n - length - 2] != '[' ||
	    strncasecmp(name + n - length - 1, p->tag, length))
		return true;
	bbfs_rc rc = snprintf(p->path + p->base, sizeof p->path - p->base, "/%s", name) < (int)(sizeof p->path - p->base) ?
		bbfs_list(p->path, slot_file, p) : BBFS_ERR;
	if (rc != BBFS_OK && rc != BBFS_ABSENT) p->slots = true;
	return !p->slots;
}
bool bbp_launch_skips_look(const bbp_folder_owner *owner)
{
	slot_probe p = {.tag = owner ? owner->tag : NULL};
	if (!bbp_launch_armed() || !p.tag || !p.tag[0] || !owner->system_folder) return false;
	int n = snprintf(p.path, sizeof p.path, "%s/%s", BB_PROGRESS_ROOT, owner->system_folder);
	if (n < 0 || n >= (int)sizeof p.path) return false;
	p.base = (size_t)n;
	bbfs_rc rc = bbfs_list(p.path, tagged_folder, &p);
	launch_now.work = p.work;   /* slot work left in it: the card's start finishes it */
	return (rc == BBFS_OK || rc == BBFS_ABSENT) && !p.slots;
}

const char *bbp_launch_end(void)
{
	const char *warning = bbp_launch_owner_warning();
	owners_free(&launch_now);
	launch_now = (launch_request){0};
	return warning;
}

/* The pre-launch's one look (BB_SLOT_PLAY's answer, menu thread): 0 when the launch goes on with that slot, kept in
 * the request only (the route binds it under the session's reservation). A folder without slot records is the
 * implicit Slot 1; a slot-managed one that could not be looked at (the engine not loaded, an SD error, work left
 * pending) gets "not ready" (BBG_BUSY), never Slot 1. */
/* The look's answer for one owner: 0 (the slot in *number, *generation) or why it does not start. */
static int judge(const launch_request *l, int result, unsigned *number, uint32_t *generation)
{
	if ((result == BBG_ABSENT || result == BBG_UNKNOWN) && !l->managed)   /* no slot records: the implicit Slot 1 */
		result = BBG_OK, *number = 0, *generation = 0;
	if (result == BBG_ABSENT || result == BBG_UNKNOWN) result = BBG_BUSY;
	if (result != BBG_OK) slot_log("slots: launch look %d (card %d, slot folder %d)\n", result, (int)l->card, (int)l->managed);
	if (result == BBG_OK && !*number && l->slot > BBP_FIRST_PLAYTHROUGH) result = BBG_HOLD;   /* no such slot */
	if (result != BBG_OK) return result;
	if (l->shown && (*number ? *number : BBP_FIRST_PLAYTHROUGH) != l->shown) return BBG_CHANGED;
	return 0;
}

int bbp_launch_verified(const char *folder, int result, unsigned number, uint32_t generation)
{
	launch_request *l = &launch_now;
	if (!l->armed || !folder || strlen(folder) >= sizeof l->folder || l->lost) return BBG_BUSY;
	int r = judge(l, result, &number, &generation);
	if (l->candidates) {   /* one owner of several: kept by its folder, decided after loading */
		if (l->ncand == l->capcand) {
			unsigned cap = l->capcand ? l->capcand * 2 : 4;
			launch_owner *grown = realloc(l->cand, cap * sizeof *grown);
			if (grown) l->cand = grown, l->capcand = cap;
		}
		char *kept = l->ncand < l->capcand ? strdup(folder) : NULL;
		if (kept)
			l->cand[l->ncand++] = (launch_owner){kept, r, number, generation};
		else
			l->lost = true;
		l->managed = 0;   /* the next owner's look starts afresh; the route sees its own owner's again */
		return l->lost ? BBG_BUSY : 0;
	}
	if (r) return r;
	l->verified = true, l->number = number, l->generation = generation;
	strcpy(l->folder, folder);
	return 0;
}

void bbp_launch_candidates(bool on)
{
	if (launch_now.armed) launch_now.candidates = on;
}

/* The owner route reached a slot-managed folder. In a launch nothing of it is finished here (the launch looked once,
 * read only; the save engine's own recovery still runs after this, as for any game); elsewhere (the Save Slots
 * screen, Earlier saves) the registered engine finishes an interrupted slot action. A full card that cannot finish one
 * now still lets the screen open on the published Slots.ini. */
bbg_result bbp_slot_recover(const bbg_game *managed, const bbp_game *game)
{
	launch_request *l = &launch_now;
	l->managed = managed->lease;
	if (l->armed) {   /* the game card's start (the player's own) finishes a slot action a power cut left */
		if (l->card && l->work && slot_ops) (void)slot_ops->recover(managed, game);
		return BBG_OK;
	}
	bbg_result r = slot_ops ? slot_ops->recover(managed, game) : BBG_BUSY;
	return r == BBG_NO_SPACE ? BBG_OK : r;
}

/* Consume just the verified answer for this folder. Recovery for the Save Slots screen is not launch permission. */
bool bbp_bind_launch_slot(const bbp_folder_owner *owner, const char *folder, uint32_t lease)
{
	(void)owner;
	launch_request *l = &launch_now;
	unsigned number = 0;
	uint32_t generation = 0;
	bool managed = l->managed && (l->armed || l->managed == lease);
	bool refused = l->lost || !folder;
	if (!refused && l->verified && !strcmp(l->folder, folder)) {
		number = l->number;
		generation = l->generation;
	} else if (!refused) {
		refused = l->slot > BBP_FIRST_PLAYTHROUGH || l->shown > BBP_FIRST_PLAYTHROUGH;
		for (unsigned i = 0; i < l->ncand; i++) {
			const launch_owner *c = &l->cand[i];
			if (strcmp(c->folder, folder)) continue;
			refused = c->result != 0;
			number = c->number;
			generation = c->generation;
			break;
		}
	}
	l->verified = false;
	owners_free(l);
	l->cand = NULL, l->ncand = l->capcand = 0;
	if (!refused && number && generation && bbp_bind_playthrough(folder, number, generation)) return true;
	bbp_bind_playthrough(NULL, 0, 0);
	if (!refused && !managed && !number) return true;   /* implicit Slot 1 */
	slot_log("slots: launch refused (a slot folder not verified)\n");
	return false;
}

#endif
