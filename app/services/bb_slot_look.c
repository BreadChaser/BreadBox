/* Save Slots reads outside the menu's gap-packed code (none of it runs per frame): the game card's slot look on the
 * index worker, and the picture of the slot Home's Continue shows. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_index.h"
#include "bb_save.h"
#include "safefile.h"
#include "bb_slot_store.h"
#include "bb_slot_ui.h"
#include "cold_code.h"
#include "bb_system.h"
#ifdef __3DS__
#include "last_picture.h"
#endif
#include "r15_screens.h"
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char bb_save_slots_label[] BB_MENU_CONST = "Save slots";

BB_FRAME_SPEED BB_MENU_CODE r15_row_view bb_save_slots_row(char *value, size_t cap, int slot)
{
 if (slot) snprintf(value, cap, "Slot %d of %d >", slot, R15_SLOT_PILL_COUNT);
 return (r15_row_view){bb_save_slots_label, slot ? value : ">", false, false, false};
}

BB_MENU_CODE bb_slot_ui_result bb_save_slots_open(const bb_system_t *system, const char *path,
                                    const char *key, const char *title, unsigned chosen_slot,
                                    bool start_on_import, void (*draw_top)(void *))
{
 return bb_slot_ui_open_game(system->id, path, key, title, (int)chosen_slot,
                             start_on_import, system->shell ? bb_card_earlier(system->shell) : NULL, draw_top);
}

const char *bb_continue_seen_state(uint32_t *crc);   /* bb_continue_read.c */

/* The game card's pills (menu thread): the slot a game continues and the slots that hold a playthrough. Never read on
 * the menu thread: a game not seen yet is looked up on the index worker by the system's own Continue check (which
 * identifies the game there, cancellably, as Home's does), and the card shows it once it is in. Three answers: not
 * looked yet (the card lights no slot), unreadable (no slot either; kept until the next forget) and a game's slots (a
 * game without Slots.ini: the implicit Slot 1). A cancelled look is never kept: the next draw asks again. */
typedef struct { uint32_t path_hash; uint8_t active, used; } slots_seen_entry;
static slots_seen_entry slots_seen;   /* the game the card shows (another game is looked up again) */
enum { LOOK_ABANDONED = -2, LOOK_RUNNING, LOOK_QUEUED, LOOK_READY, LOOK_CANCELED };
typedef struct {
	int state;
	bool canceled;
	unsigned epoch;   /* look_epoch when it started: a look begun before a forget is never kept */
	const bb_system_t *system;
	slots_seen_entry seen;
	char path[512], key[256];
} slots_look;
static slots_look *slots_looking;
static unsigned look_epoch;

unsigned bb_continue_slot_seen(bool reset);   /* bb_continue_read.c: what the last Continue check read */
unsigned bb_continue_used_seen(void);
static bool look_cancel(void *arg)
{
	slots_look *l = arg;
	return __atomic_load_n(&l->canceled, __ATOMIC_ACQUIRE) || bb_index_cancelled();
}
/* Index worker only. */
static void look_job(void *arg)
{
	slots_look *l = arg;
	int state = LOOK_QUEUED;
	if (!__atomic_compare_exchange_n(&l->state, &state, LOOK_RUNNING, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
		free(l);   /* the menu abandoned a queued look */
		return;
	}
	uint32_t saved = 0;
	(void)bb_continue_slot_seen(true);
	safe_set_read_cancel(look_cancel, l);
	unsigned seen[2] = {0};
	const bb_shell_ops *shell = l->system->shell;
#if BB_PS1_FOLDERS
	if (shell->legacy_continue && shell->legacy_continue->card_lookup) {
		/* bb_library_resolve returns the play log's <system>:<key>. */
		const char *key = strchr(l->key, ':');
		char name[512];
		if (key) shell->legacy_continue->card_lookup(l->path, name, sizeof name, key + 1, seen);
	} else
#endif
	if (shell->continue_path) {
		(void)shell->continue_path(l->path, &saved, look_cancel, l);
		seen[1] = bb_continue_used_seen();
		if (seen[1]) seen[0] = bb_continue_slot_seen(false);  /* only a settled folder */
	}
	safe_set_read_cancel(NULL, NULL);
	(void)bb_continue_slot_seen(true);
	l->seen.active = (uint8_t)seen[0];
	l->seen.used = (uint8_t)seen[1];
	__atomic_store_n(&l->state, look_cancel(l) ? LOOK_CANCELED : LOOK_READY, __ATOMIC_RELEASE);
}

/* The cartridge preview can hold the same game lease as a foreground Save
 * Slots visit. Let a running look return it, without waiting for a queued one. */
bool bb_save_slots_stop_look(void)
{
	slots_look *l = slots_looking;
	if (!l) return true;
	int state = LOOK_QUEUED;
	if (__atomic_compare_exchange_n(&l->state, &state, LOOK_ABANDONED, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
		slots_looking = NULL;
		return true;
	}
	if (state != LOOK_RUNNING) return true;
	__atomic_store_n(&l->canceled, true, __ATOMIC_RELEASE);
	return false;
}

/* A launch or a slot action changed the slots (the one route for every change): every look so far, kept or still
 * running, is out of date, and Home's Continue reads its slot again (bb_save_slots_epoch). */
extern void bbg_owner_id_drop(void) __attribute__((weak));

void bb_save_slots_forget(void)
{
	slots_seen = (slots_seen_entry){0};
	look_epoch++;
	if (bbg_owner_id_drop) bbg_owner_id_drop();
}
BB_FRAME_SPEED unsigned bb_save_slots_epoch(void) { return look_epoch; }

int bb_save_slots_active(const bb_system_t *system, const char *path, const char *key, bool *occupied)
{
	if (!system || !system->shell || !key || !path || !path[0]) return 0;
	static unsigned later_seen;
	unsigned later = bb_later_epoch();
	if (later != later_seen) { later_seen = later; bb_save_slots_forget(); }   /* a move or a write was queued or finished since: no older look stands (it may have read a game the move held) */
	uint32_t h = 2166136261u;
	for (const char *p = path; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
	h |= 1u;   /* never 0, the empty entry */
	static uint32_t owner_id_game;
	if (owner_id_game != h) {
		owner_id_game = h;
		if (bbg_owner_id_drop) bbg_owner_id_drop();
	}
	slots_look *l = slots_looking;
	int state = l ? __atomic_load_n(&l->state, __ATOMIC_ACQUIRE) : LOOK_QUEUED;
	if (state >= LOOK_READY) {
		if (state == LOOK_READY && l->epoch == look_epoch) slots_seen = l->seen;   /* unreadable: active 0 */
		free(l);
		slots_looking = l = NULL;
	}
	const slots_seen_entry *e = &slots_seen;
	if (e->path_hash != h) {
		if (!l && bb_later_continue_idle() && strlen(path) < sizeof l->path && strlen(key) < sizeof l->key && (l = calloc(1, sizeof *l))) {
			l->state = LOOK_QUEUED;
			l->system = system;
			l->epoch = look_epoch;
			l->seen.path_hash = h;
			memcpy(l->key, key, strlen(key) + 1);
			memcpy(l->path, path, strlen(path) + 1);
			if (bb_index_defer_low(look_job, l)) slots_looking = l;
			else free(l);
		}
		return 0;   /* not looked yet: no slot lit */
	}
	if (occupied && (e->used & 0x80))
		for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++) occupied[i] = (e->used >> i) & 1u;
	return e->active;
}

#ifdef __3DS__
/* A slot's own picture: the Continue point the check read has its thumbnail beside it (base.thm, the same checksum),
 * fitted like the TV's picture. Never another slot's or the last game's frame: none, no picture. */
bool bb_slot_picture(u16 *px)
{
 char thm[520];uint32_t crc;
 const char *base=bb_continue_seen_state(&crc);
 if(!base || snprintf(thm,sizeof(thm),"%s.thm",base)>=(int)sizeof(thm))return false;
 FILE *f=fopen(thm,"rb");
 if(!f)return false;
 struct {char magic[8];uint32_t crc,saved,played;uint16_t w,h;} t;   // bb_save.c's thumbnail header
 bool ok=fread(&t,1,sizeof(t),f)==sizeof(t) && !memcmp(t.magic,"BBTHUMB1",8) && t.crc==crc &&
  t.w && t.h && t.w<=BB_THUMB_MAX_W && t.h<=BB_THUMB_MAX_H;
 u16 *src=ok?malloc((size_t)t.w*t.h*2):NULL;
 ok=src && fread(src,2,(size_t)t.w*t.h,f)==(size_t)t.w*t.h;
 fclose(f);
 if(ok)bb_last_picture_fit(src,t.w,t.h,t.w,px);
 free(src);
 return ok;
}
#endif
#endif
