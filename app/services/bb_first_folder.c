/* A first Play's folder, made by the save worker after the game has started (bb_first_folder.h). GPL-2.0-or-later.
 *
 * Why this is safe: the route asks for it only for a game with no folder and nothing earlier on the card, decided by the
 * unchanged route under the game's lease. The folder transaction is the same one the wait ran (bbp_publish_game_folder:
 * the same folders, files, fences and renames in the same order), only on the save worker. Every save of the session is
 * a later job queued behind it: no job passes a progress job, and while a folder job is pending none runs inline on the
 * caller (bb_later.c). The live folder appears only when the transaction installs it, so the game's reads before that
 * see an empty game, which it is. If the folder cannot be made, the saves behind it find no folder and fail with the
 * usual notices; no writer creates the game's folder itself, nothing earlier existed, and the next Play recovers the
 * interrupted transaction or makes the folder again. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_first_folder.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef __3DS__
#include <3ds.h>
#else
#include <time.h>
#endif
#include "bb_move.h"
#include "bb_gen.h"
#include "bb_paths.h"
#include "bb_progress_files.h"
#include "cold_code.h"

#ifdef __3DS__
BB_MENU_OBJECT;
#endif

#define BBP_FOLDER_NAME_LINKAGE static
#define bbp_game_folder_path first_folder_path   /* the module's own copy is not exported */
#include "bb_folder_name.inc"
#undef bbp_game_folder_path

void log_printf(const char *fmt, ...) __attribute__((weak));
/* Console builds: the folder module's own check is another address than the app's entry point (folders_bridge.c). */
bool bbp_is_cartridge_verify(bbp_owner_result (*verify)(const char *, void *)) __attribute__((weak));

enum { NAME_BYTES = 256, PATH_BYTES = 512, RECORD_BYTES = 128 };

/* One record per fast start, published whole through one pointer and never changed afterwards (only its "made"
 * flag), so a reader on another thread never sees a mixed path or name. The record two starts back is freed. */
typedef struct { char path[PATH_BYTES], save_name[BBG_SAVE_NAME]; bool made; } told_record;
struct bbp_first_folder {
	bbp_folder_owner spec;
	bbm_game move;
	bbp_game old;
	bbp_cartridge_owner check;
	unsigned char record[RECORD_BYTES];
	char system_folder[64], title[NAME_BYTES], tag[64];
	char old_system[32], old_key[NAME_BYTES], old_history[NAME_BYTES], old_save_dir[PATH_BYTES], dest_history[NAME_BYTES];
	char path[PATH_BYTES];
	told_record *told;   /* this job's record: closed when the job finishes, made or not */
};

static unsigned pending;
static int last;
static bbp_first_folder *failed;   /* the last job, kept after it failed: a write into its folder makes the folder again */
/* The newest job's folder and the save name it records (what bbp_owner_save_name gives the publisher), answered for
 * that folder until the folder holds its own record: the session builds its save paths before the worker is done. */
static told_record *told, *told_before;   /* heap: zeroed static room is scarce */

static bool copy(char *to, size_t cap, const char *from)
{
	if (!from) { to[0] = 0; return true; }
	size_t n = strlen(from);
	if (n >= cap) return false;
	memcpy(to, from, n + 1);
	return true;
}

/* Exactly what bbp_publish_game_folder and the swap read from the request; anything else stays empty. */
static bool copy_request(bbp_first_folder *j, const bbp_folder_owner *o)
{
	const bbp_cartridge_owner *c = o->context;
	bool cartridge = bbp_is_cartridge_verify ? bbp_is_cartridge_verify(o->verify) : o->verify == bbp_verify_cartridge_owner;
	if (o->fill || o->batch || o->known_live || !cartridge || !c ||
	    c->record != o->owner_record || !o->owner_record || !o->owner_bytes || o->owner_bytes > sizeof j->record)
		return false;
	memcpy(j->record, o->owner_record, o->owner_bytes);
	j->check = *c;
	j->check.record = j->record;
	if (!copy(j->system_folder, sizeof j->system_folder, o->system_folder) || !copy(j->title, sizeof j->title, o->title) ||
	    !copy(j->tag, sizeof j->tag, o->tag))
		return false;
	j->spec = (bbp_folder_owner){
		.system_folder = j->system_folder, .title = j->title, .tag = j->tag,
		.owner_record = j->record, .owner_bytes = o->owner_bytes,
		.verify = o->verify, .context = &j->check, .lease = o->lease,
		.folder_authoritative = o->folder_authoritative, .keeps_flat = o->keeps_flat,
	};
	if (!o->move) return true;
	const bbp_game *old = o->move->old;
	if (!old || old->progress_dir || old->save_name) return false;
	if (!copy(j->old_system, sizeof j->old_system, old->system) || !copy(j->old_key, sizeof j->old_key, old->key) ||
	    !copy(j->old_history, sizeof j->old_history, old->history_key) ||
	    !copy(j->old_save_dir, sizeof j->old_save_dir, old->save_dir) ||
	    !copy(j->dest_history, sizeof j->dest_history, o->move->dest_history_key))
		return false;
	j->old = (bbp_game){.system = old->system ? j->old_system : NULL, .key = old->key ? j->old_key : NULL,
		.save_dir = old->save_dir ? j->old_save_dir : NULL, .history_key = old->history_key ? j->old_history : NULL};
	j->move = (bbm_game){.old = &j->old, .dest_history_key = o->move->dest_history_key ? j->dest_history : NULL};
	j->spec.move = &j->move;
	return true;
}

bbp_first_folder *bbp_first_folder_prepare(char *out, size_t cap, const bbp_folder_owner *owner)
{
	if (!owner || !cap) return NULL;
	bbp_first_folder *j = calloc(1, sizeof *j);
	struct stat st;
	errno = 0;
	if (!j || !copy_request(j, owner) ||
	    !first_folder_path(j->path, sizeof j->path, j->system_folder, j->title, j->tag) || strlen(j->path) >= cap ||
	    !stat(j->path, &st) || errno != ENOENT) {   /* the first name taken, or the card unreadable: the wait decides */
		free(j);
		return NULL;
	}
	memcpy(out, j->path, strlen(j->path) + 1);
	char name[GAME_NAME_MAX + 1];
	if (!title_part(name, j->title, j->tag) || !bbg_save_name_valid(name)) snprintf(name, sizeof name, "Save");
	told_record *r = calloc(1, sizeof *r);
	if (!r) {   /* no record: the paths could not be built before the folder exists, so wait for it */
		free(j);
		return NULL;
	}
	snprintf(r->path, sizeof r->path, "%s", j->path);
	snprintf(r->save_name, sizeof r->save_name, "%s", name);
	j->told = r;
	if (!__atomic_load_n(&pending, __ATOMIC_ACQUIRE)) free(told_before);   /* two starts back, its job long done */
	free(__atomic_exchange_n(&failed, NULL, __ATOMIC_ACQ_REL));   /* an earlier game's: its next Play makes it */
	told_before = __atomic_exchange_n(&told, r, __ATOMIC_ACQ_REL);
	__atomic_add_fetch(&pending, 1, __ATOMIC_ACQ_REL);
	return j;
}

void bbp_first_folder_run(void *job)
{
	bbp_first_folder *j = job;
	char made[PATH_BYTES];
	bool published = bbp_publish_game_folder(made, sizeof made, &j->spec);
	bool ok = published && !strcmp(made, j->path);
	if (log_printf) log_printf("first play: folder %s %s\n", ok ? "made" : "NOT made", j->path);
	__atomic_store_n(&last, ok ? 1 : -1, __ATOMIC_RELEASE);
	__atomic_store_n(&j->told->made, true, __ATOMIC_RELEASE);   /* made or not: from now on the folder's own record decides */
	if (published) free(j);   /* already published (even under a fallback name): retrying would create a duplicate owner */
	else free(__atomic_exchange_n(&failed, j, __ATOMIC_ACQ_REL));
	__atomic_sub_fetch(&pending, 1, __ATOMIC_ACQ_REL);
}

void bbp_first_folder_discard(bbp_first_folder *job)
{
	if (!job) return;
	__atomic_store_n(&job->told->made, true, __ATOMIC_RELEASE);
	free(job);
	__atomic_sub_fetch(&pending, 1, __ATOMIC_ACQ_REL);
}

bool bbp_first_folder_save_name(const char *progress_dir, char *out, size_t cap)
{
	const told_record *r = __atomic_load_n(&told, __ATOMIC_ACQUIRE);
	if (!progress_dir || !r || __atomic_load_n(&r->made, __ATOMIC_ACQUIRE) || strcmp(progress_dir, r->path) ||
	    strlen(r->save_name) >= cap)
		return false;
	memcpy(out, r->save_name, strlen(r->save_name) + 1);
	return true;
}

/* Only the exact implicit slot of a newly reserved, still unpublished
 * folder. Once the worker finishes, normal recovery reads always win. */
bool bbp_first_folder_empty(const char *base, const char *battery)
{
	const told_record *r = __atomic_load_n(&told, __ATOMIC_ACQUIRE);
	if (!base || !battery || !r || __atomic_load_n(&r->made, __ATOMIC_ACQUIRE)) return false;
	char dir[PATH_BYTES];
	int n = bbp_progress_slot_dir(dir, sizeof dir, r->path, BBP_FIRST_PLAYTHROUGH);
	return n > 0 && n < (int)sizeof dir && !strcmp(dir, base) &&
	       !strncmp(dir, battery, n) && strrchr(battery, '/') == battery + n;
}

void bbp_first_folder_gate(const char *path)
{
	const told_record *r = __atomic_load_n(&told, __ATOMIC_ACQUIRE);
	if (!path || !r || (!__atomic_load_n(&pending, __ATOMIC_ACQUIRE) && !__atomic_load_n(&failed, __ATOMIC_ACQUIRE)))
		return;
	size_t n = strlen(r->path);
	if (strncmp(path, r->path, n) || (path[n] && path[n] != '/')) return;
	for (;;) {
		while (__atomic_load_n(&pending, __ATOMIC_ACQUIRE)) {
#ifdef __3DS__
			svcSleepThread(10000000LL);
#else
			struct timespec pause = {.tv_nsec = 10000000};
			nanosleep(&pause, NULL);
#endif
		}
		/* The job failed (a full card, a card error): this write makes the folder again first, one writer at a time
		 * (pending held); a new failure is kept for the next write or "Try again". */
		unsigned none = 0;
		if (!__atomic_load_n(&failed, __ATOMIC_ACQUIRE)) return;
		if (!__atomic_compare_exchange_n(&pending, &none, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
		bbp_first_folder *j = __atomic_exchange_n(&failed, NULL, __ATOMIC_ACQ_REL);
		if (j) bbp_first_folder_run(j);
		else __atomic_sub_fetch(&pending, 1, __ATOMIC_ACQ_REL);
		return;
	}
}

unsigned bbp_first_folder_pending(void) { return __atomic_load_n(&pending, __ATOMIC_ACQUIRE); }
int bbp_first_folder_last(void) { return __atomic_load_n(&last, __ATOMIC_ACQUIRE); }
#endif
