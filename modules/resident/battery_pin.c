/* GPL-2.0-or-later. A state puts an older game over a save that may have moved on. The game's next save would then
 * write its older view over the newer one, and the Backups ring (ten entries, shared with postcards) would forget the
 * newer one. So the save on the card is pinned (HIST_CARD_PIN: kept by the ten-pin rule, never pushed out by the ring)
 * at the one moment it is lost: the first write that changes the file after such a state was loaded. That write is on
 * the writer thread, in front of the overwrite, and without the pin there is no write ("Not saved. Check the SD
 * card."): nothing is refused at the load, and nothing waits for the card during play or a rewind.
 *
 * Compiled into the boot-loaded resident module (BB_RESIDENT_MODULE_BUILD: every call back into the app goes through the
 * import table) and, on the host, included by app/ui/battery_pin.c with direct calls. The per-step parts of the rewind
 * gate (the `rewound` flag, bb_save_rewinding, the capture copy) stay in the app: they run while the game plays.
 *
 * Bookkeeping is two counters, each with one writer: `loads` counts the states loaded over a save that may be newer
 * (main thread), `pinned_for` is the count the card's file has been pinned for (writer thread); a write that changes the
 * file while the two differ pins the file first. Plain atomics are enough: no thread waits for another, and a stale
 * `pinned_for` only ever reads as "not pinned yet", which costs one dedupable pin.
 *
 * THE COMPARISON IMAGE. A state file carries a copy of the battery after its core: it is a comparison image, not the
 * battery (a load restores the card's save into the core and only compares the image with it; nothing may restore a
 * battery from it). While the pin is armed (an older game runs over a save that is not pinned yet) a state captured
 * from that game would carry the older view over the unpinned save into a later session, whose load could not tell. So
 * the image is made unequal to the card then: its first byte is flipped (image_mark, the only place that writes the
 * image and, with image_equal, the only one that reads it). That is needed only when the battery IS the card's (its CRC
 * is the durable one's): a battery that differs from the card already makes an image that differs, and it is not marked,
 * so a flip can never turn it into the card's. A state captured while the writer is still pinning and writing a newer
 * battery is unmarked for the same reason: once that write is made the image is the card's save and the pin is done.
 * Loading a marked state sees "image differs from the card" and arms the pin again, in any session, with no file beside
 * the save to be cut, blocked or raced. Theoretical miss: the card's battery later equals the marked image exactly; then
 * that load does not arm (the behaviour without a pin; no data is damaged). Rewind images are RAM snapshots of the core
 * and never carry the mark. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bb_save.h"
#include "bb_state_disk.h"
#include "history.h"
#include "safefile.h"

#ifdef BB_RESIDENT_MODULE_BUILD
#include "resident_module.h"
#ifdef __arm__
#include "mod_libc.h"
#else
#include <string.h>
#endif
/* The app's functions, through the import table (menu_runtime.c holds it). */
extern const bb_resident_imports *mod_imports(void);
extern void *mod_malloc(size_t size);
#define PIN_CRC32 mod_imports()->room2_cheat_io->crc32
#define PIN_SAFE_LOAD mod_imports()->pin_safe_load
#define PIN_HISTORY_ADD mod_imports()->pin_history_add
#define PIN_HISTORY_HAS_PIN mod_imports()->pin_history_has_pin
#define PIN_SAVE_FLUSH mod_imports()->pin_save_flush
#define PIN_DURABLE_CRC mod_imports()->pin_durable_crc
#define PIN_SESSION_OPS mod_imports()->pin_session_ops
#define PIN_SET_SESSION_OPS mod_imports()->pin_set_session_ops
#define PIN_ALLOC mod_malloc
#define PIN_PUB(fn) mod_##fn
#else
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
extern const bb_save_ops *bb_save_session_ops;   /* bb_save.c: the session's save ops (its `ops`) */
uint32_t bb_save_durable_crc(void);   /* bb_save.c: the CRC of the battery on the card, as the writer last made it */
bool bb_pin_import_has_pin(const char *key, const void *data, size_t n);   /* app/ui/battery_pin.c */
#define PIN_CRC32 crc32
#define PIN_SAFE_LOAD safe_load
#define PIN_HISTORY_ADD history_add_quiet
#define PIN_HISTORY_HAS_PIN bb_pin_import_has_pin
#define PIN_SAVE_FLUSH bb_save_flush
#define PIN_DURABLE_CRC bb_save_durable_crc
#define PIN_SESSION_OPS() bb_save_session_ops
#define PIN_SET_SESSION_OPS(p) (bb_save_session_ops = (p))
#define PIN_ALLOC malloc
#define PIN_PUB(fn) fn
#endif

static unsigned loads, pinned_for;
static uint32_t launch_crc;   /* the battery's CRC when the session began */
static const bb_state_header *stash;   /* the state file being loaded: its comparison image is its last bytes */
/* The session's save ops with the state load noted: one heap block for the process, reused by every session and never
 * freed. */
static struct pin_ops {
	bb_save_ops ops;
	bb_state_result (*load)(const void *, size_t, bool);
	bool ok;   /* the last state load was accepted by the core */
} *patched;

static unsigned arm_state(unsigned *pinned)
{
	unsigned l = __atomic_load_n(&loads, __ATOMIC_ACQUIRE);
	*pinned = __atomic_load_n(&pinned_for, __ATOMIC_ACQUIRE);
	return l;
}

/* The comparison image: written by image_mark, read by image_equal, nowhere else. */
static void image_mark(unsigned char *image) { image[0] ^= 0xff; }
static bool image_equal(const bb_state_header *h, const void *card, size_t n)
{
	return h && memcmp(card, (const unsigned char *)(h + 1) + h->bytes - n, n) == 0;
}

/* An older game now runs over the card's save. */
static void state_loaded(void)
{
	__atomic_add_fetch(&loads, 1, __ATOMIC_ACQ_REL);
}

/* The app's battery_pin_* calls land here (same signatures, so bb_save.c keeps its sizes). */
void *PIN_PUB(battery_pin_state_file)(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info)
{
	void *h = PIN_SAFE_LOAD(path, fmt, skip, info);
	stash = h;
	return h;
}

/* The state loaded: the card's save goes back into the core; an accepted load whose image is not the card's arms the pin. */
void *PIN_PUB(battery_pin_image_adopt)(void *dst, const void *card_save, size_t n)
{
	bool accepted = !patched || patched->ok;   /* only a load the core accepted puts an older game over the save */
	bool differs = !image_equal(stash, card_save, n);
	stash = NULL;
	if (patched)
		patched->ok = false;
	if (accepted && differs)
		state_loaded();
	return memcpy(dst, card_save, n);
}

/* A state is saved: the comparison image of its battery, marked while the pin is armed. */
void *PIN_PUB(battery_pin_image_copy)(void *dst, const void *src, size_t n)
{
	memcpy(dst, src, n);
	bool card = n && PIN_CRC32(0, dst, n) == PIN_DURABLE_CRC();   /* before the counters: a durable CRC seen here is behind its pin */
	unsigned pinned;
	unsigned want = arm_state(&pinned);   /* (two statements: the output parameter is read after the call) */
	if (card && want != pinned)
		image_mark(dst);   /* only an image that IS the card's battery needs the mark: any other differs from the card already */
	return dst;
}

/* The core's state load, as the save service sees it: whether it succeeded decides if a load arms the pin. */
static bb_state_result load_noted(const void *buf, size_t len, bool keep_battery)
{
	bb_state_result r = patched->load(buf, len, keep_battery);
	patched->ok = r == BB_STATE_OK;
	return r;
}

/* The block of save ops with the load noted; false: no memory (the loads then arm whatever the core says: the safe side). */
static bool ops_block(void)
{
	if (!patched)
		patched = PIN_ALLOC(sizeof(*patched));
	return patched != NULL;
}

/* Session start (bb_save_begin's first battery CRC, before the core starts): the counters start blank. */
uint32_t PIN_PUB(battery_pin_crc)(uint32_t seed, const void *data, size_t n)
{
	uint32_t crc = PIN_CRC32(seed, data, n);
	__atomic_store_n(&loads, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&pinned_for, 0, __ATOMIC_RELEASE);
	stash = NULL;
	launch_crc = crc;
	if (ops_block()) {
		const bb_save_ops *session = PIN_SESSION_OPS();
		patched->ops = *session;
		patched->load = session->state_load;
		patched->ok = false;
		patched->ops.state_load = load_noted;
		PIN_SET_SESSION_OPS(&patched->ops);
	}
	return crc;
}

/* The first step of a rewind session (the cold part; the app keeps the `rewound` flag and asks only at a session's first
 * step): the game's battery RAM may be newer than the card's save (a save the game made a moment ago that no autosave has
 * written yet), and the older game the step loads would take it with it. So at every session start the RAM is compared
 * with the card's battery (the autosave's own change test: one CRC of the battery, once per session, none per step or
 * capture) and a changed one is forced onto the card first; then the pin is armed, so the older game's own write pins what
 * is on the card (when the card's battery is still the launch one, no game of this session's history can be older than it:
 * nothing to arm). False: it did not reach the card, the session is not begun, and the next step asks again. A session
 * without a battery (its ops are not the pin's block) has nothing to arm. */
bool PIN_PUB(battery_pin_rewind_arm)(void)
{
	if (!patched || PIN_SESSION_OPS() != &patched->ops)
		return true;
	void *ram = NULL;
	size_t n = 0;
	bool changed = patched->ops.battery && patched->ops.battery(&ram, &n) && ram && n &&
		PIN_CRC32(0, ram, n) != PIN_DURABLE_CRC();
	if (changed && !PIN_SAVE_FLUSH())
		return false;
	if (changed || PIN_DURABLE_CRC() != launch_crc)   /* the card's battery moved on since the launch */
		state_loaded();
	return true;
}

/* Writer thread, in front of an overwrite of the save file by new content: its old content (prior) is pinned, once per
 * load. False: no pin, no write. */
static bool prior_pinned(const char *key, const void *prior, size_t n)
{
	unsigned done, want = arm_state(&done);
	if (want == done)
		return true;
	if (!PIN_HISTORY_HAS_PIN(key, prior, n) &&
	    !(PIN_HISTORY_ADD(key, HIST_CARD_PIN, ".sav", prior, n) && PIN_HISTORY_HAS_PIN(key, prior, n)))
		return false;
	__atomic_store_n(&pinned_for, want, __ATOMIC_RELEASE);
	return true;
}

/* persist_body's history_add_quiet for the file's old content: the pin first (writer thread). False: no pin, no write. */
bool PIN_PUB(battery_pin_history_add)(const char *key, hist_kind_t kind, const char *ext, const void *data, size_t n)
{
	return prior_pinned(key, data, n) && PIN_HISTORY_ADD(key, kind, ext, data, n);
}
