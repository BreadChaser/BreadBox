// Memory cards on the SD card. Card 1 is
// normally the core's SAVE_RAM, kept as <game>.srm; card 2 (and card 1 "per
// disc" or "shared") are files the core names. All are written crash-safe
// with a backup (safefile.h) only when they changed, read from their best
// good copy (exact size, "MC" header, PS1 checksums), and a card that could
// not be written stays due: it is tried again every CARD_RETRY_MS and the
// player is told. Copies go to the save backups (history.h): the card when
// the game started, the first card of each day, and a pinned copy before
// the game formats or empties it. A card that could not be read at all is
// reported before the game runs (cards_trouble).
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "libretro.h"
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "audio_boost.h"
#include "memory_cards.h"
#include "emu.h"
#include "bb_final.h"
#ifdef __3DS__
#include "bb_save.h"
#include "bb_loading.h"
#endif
#include "cold_code.h"
#ifdef __3DS__
#define CARDS_COLD __attribute__((optimize("Oz")))
#else
#define CARDS_COLD
#endif
#if defined(__3DS__) || defined(BB_PS1_CARD_CLOSE_TEST)
#include "bb_platform.h"
#endif
#include "ps1_pad.h"
#include "ps1_disc_serial.h"
#include "clip.h"
#include "history.h"
#include "ui_words.h"
#include "disc_thread.h"
#include "saveid.h"
#if BB_PS1_FOLDERS
#include "ps1_progress_paths.h"
#endif

// What a memory card file is (safefile.h): its exact size and the header the
// core looks at first ...
static bool card_head_ok(const void *head)
{
	const u8 *h = head;
	return h[0] == 'M' && h[1] == 'C';
}

// ... and, to be a good copy, the checksums the PS1 BIOS (and the HLE BIOS)
// write: byte 127 of the header frame and of the 15 directory frames is the
// XOR of the other 127. A card with a good header and a garbage directory is
// "weak": loaded only without a good copy, and never pushes a good backup out.
static bool card_deep_ok(const void *data, size_t size)
{
 size_t prefix=card_prefix(size);size-=prefix;
 const u8 *c = (const u8 *)data+prefix;
 if(!card_head_ok(c))return false;
	if (size < 16 * 128)
		return false;
	for (int f = 0; f < 16; f++) {
		u8 x = 0;
		for (int i = 0; i < 127; i++)
			x ^= c[f * 128 + i];
		if (x != c[f * 128 + 127])
			return false;
	}
	return true;
}

static safe_format_t card_format(size_t size)
{
	return (safe_format_t){ size, card_prefix(size)?0:2, card_prefix(size)?NULL:card_head_ok, card_deep_ok, NULL, {NULL} };
}

// backups: <dir>/<group><ext> keeps its copies under <group>
typedef struct {
	char group[PATH_LEN];
	char ext[16];
} card_hist_t;

static void card_hist_init(card_hist_t *h, const char *path)
{
	const char *base = strrchr(path, '/');
	base = base ? base + 1 : path;
	snprintf(h->group, sizeof(h->group), "%s", base);
	char *dot = strrchr(h->group, '.');
	h->ext[0] = 0;
	if (dot && strlen(dot) < sizeof(h->ext)) {
		snprintf(h->ext, sizeof(h->ext), "%s", dot);
		*dot = 0;
	}
}

// saves on a card: directory frames whose block is the first of a save
int card_saves(const void *data, size_t size)
{
	size_t prefix=card_prefix(size);size-=prefix;
 const u8 *c = (const u8 *)data+prefix;
	int n = 0;
	for (int f = 1; f < 16 && (size_t)(f + 1) * 128 <= size; f++)
		n += (c[f * 128] & 0xf) == 1 && (c[f * 128] & 0xf0) == 0x50;
	return n;
}

// a game started: copy the card as loaded (and the first one of the day)
static void card_session_copy(const card_hist_t *h, const void *data, size_t size)
{
	if (!clip_replay_session && h->ext[0])
		history_card_start(h->group, h->ext, data, size);
}

// The game is about to write a card with far fewer saves than the SD card
// holds (formatted, or most saves deleted): pin the SD card's version.
static bool card_pin_if_emptied(const card_hist_t *h, const void *old, const void *now, size_t size)
{
	int before = old ? card_saves(old, size) : 0, after = card_saves(now, size);
	if (!before || !h->ext[0] || !(after == 0 || (before - after >= 2 && after * 2 <= before)))
		return false;
	log_printf("memory card %s%s: %d saves -> %d, pinned a copy\n", h->group, h->ext, before, after);
	return history_add(h->group, HIST_CARD_PIN, h->ext, old, size);
}

static void card_alerts(bool pinned, bool ok)
{
	if (pinned) emu_osd_alert("The game emptied the memory card: a copy of the old card is in Backups");
	if (!ok) emu_osd_alert("Could not save the memory card. Is the SD card full?");
}

#define CARD_RETRY_MS (30 * 1000)   // a failed memory card write is tried again

// A memory card file into data: its best good copy, repaired when it came
// from the backup. Damaged without a good copy (CARD_DAMAGED), or a copy the
// SD card could not read or no memory to read it (CARD_UNREAD): data keeps the
// empty card the core made, the card is locked (never written over) and
// cards_trouble() reports it. Only "no such file" is a new card (CARD_OK).
typedef enum { CARD_OK, CARD_UNSAVED, CARD_UNREAD, CARD_DAMAGED } card_load_t;
static CARDS_COLD card_load_t card_load(const char *path, void *data, size_t size, const char *label)
{
	safe_format_t fmt = card_format(size);
	safe_info_t info;
	void *card = safe_load(path, &fmt, 0, &info);
	if (!card) {
		switch (info.outcome) {
		case SAFE_ABSENT:
			return CARD_OK;
		case SAFE_DAMAGED:
			log_printf("%s %s damaged, no good copy\n", label, path);
			return CARD_DAMAGED;
		default:   // never write over a card we could not read
			log_printf("%s %s: could not be read (%s)\n", label, path,
				info.outcome == SAFE_NO_MEMORY ? "no memory" : "SD card error");
			return CARD_UNREAD;
		}
	}
	memcpy(data, card, size);
	free(card);
	if (info.weak) {
		log_printf("%s %s fails its checksums and has no good copy: loaded as it is\n", label, path);
		emu_osd_alert("Memory card file looks damaged and has no backup: loaded it as it is");
	}
	if (info.from == SAFE_CURRENT) {
		log_printf("loaded %s %s\n", label, path);
		return CARD_OK;
	}
	log_printf("%s %s damaged: loaded the %s\n", label, path, info.from == SAFE_BACKUP ? "backup" : "unfinished copy");
	if (safe_repair(path, &fmt, data, info.from)) {
		emu_osd_alert("Memory card was damaged: restored the backup");
		return CARD_OK;
	}
	log_printf("%s: could not repair %s\n", label, path);
	emu_osd_alert("Memory card was damaged: loaded the backup, could not fix the file");
	return CARD_UNSAVED;
}

static CARDS_COLD bool card_write(const char *path, const void *data, const void *shadow, size_t size, const char *label,
	card_hist_t *h, bool *deferred_pin)
{
	safe_format_t fmt = card_format(size);
	bool pinned = card_pin_if_emptied(h, shadow, data, size);
	bool ok = safe_write(path, &fmt, data, true);
	if (ok) log_printf("saved %s %s\n", label, path);
	else log_printf("%s: could not write %s\n", label, path);
	if (deferred_pin) *deferred_pin = pinned;
	else card_alerts(pinned, ok);
	return ok;
}

#include "card_play.inc"

static bool size_of_path(const char *path)
{
	struct stat st;
	char bak[PATH_LEN + 8];
	snprintf(bak, sizeof(bak), "%s.bak", path);
	return stat(path, &st) == 0 || stat(bak, &st) == 0;
}

static card_trouble_t trouble_of(card_load_t r)
{
	return r == CARD_UNREAD ? CARD_TROUBLE_MEMORY : r == CARD_DAMAGED ? CARD_TROUBLE_DAMAGED : CARD_TROUBLE_NONE;
}

// memory card 1 lives in the core's SAVE_RAM; we persist it as <game>.srm
static u8 *srm_shadow;        // what the SD card holds
static bool srm_dirty;        // a write failed: the card still needs writing
static bool srm_locked;       // could not be read: never written over
static card_trouble_t srm_trouble;
/* Keep the card retry clock aligned without moving the following frame state. */
static u64 srm_retry_at __attribute__((aligned(16)));
static char srm_path[PATH_LEN];
static card_hist_t srm_hist;
static BB_LATE_BSS unsigned startup_copies;
static BB_LATE_BSS bool session_accepted;

static BB_MENU_CODE BB_COLD_SIZE void snapshot_card(unsigned bit, const card_hist_t *hist,
	const void *data, size_t size)
{
	if (session_accepted) {
		if (data) card_session_copy(hist, data, size);
	} else if (data) startup_copies |= bit;
	else startup_copies &= ~bit;
}

static CARDS_COLD void srm_load(void)
{
	void *mem = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);

	free(srm_shadow);
	srm_shadow = NULL;
	srm_dirty = srm_locked = false;
	srm_trouble = CARD_TROUBLE_NONE;
	srm_retry_at = 0;
	if (!mem || !size)
		return;
	bool had = size_of_path(srm_path);
	card_load_t r = card_load(srm_path, mem, size, "memory card");
	srm_trouble = trouble_of(r);
	srm_locked = srm_trouble != CARD_TROUBLE_NONE;
	srm_dirty = r == CARD_UNSAVED;   // never shadowed: written again soon
	srm_shadow = malloc(size);
	if (srm_shadow)
		memcpy(srm_shadow, mem, size);
	else { srm_locked = true; srm_trouble = CARD_TROUBLE_MEMORY; }
	if (had && !srm_locked)
		snapshot_card(1, &srm_hist, srm_shadow, size);
}

// true when the card changed and was written
static CARDS_COLD bool srm_save(void)
{
	void *mem = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);

	if (!mem || !size || !srm_path[0] || clip_replay_session || srm_locked)
		return false;
	if (!srm_dirty && srm_shadow && memcmp(srm_shadow, mem, size) == 0)
		return false;
	if (srm_dirty && osGetTime() < srm_retry_at)
		return false;
	if (capture_card(0, mem, 0, size, &srm_shadow, &srm_dirty, &srm_retry_at,
		srm_path, "memory card", &srm_hist)) return false;
	if (!card_write(srm_path, mem, srm_shadow, size, "memory card", &srm_hist, NULL)) {
		srm_dirty = true;
		srm_retry_at = osGetTime() + CARD_RETRY_MS;
		return false;
	}
	srm_dirty = false;
	if (srm_shadow)
		memcpy(srm_shadow, mem, size);
	return true;
}

// Memory cards the core keeps in files of its own (card 2, card 1 "per disc"
// or "shared"): the core would write them in place, 128 bytes at a time, and
// read whatever is there. Instead BreadBox reads them here (best good copy, like
// <game>.srm), then takes the file name away from the core: it keeps the card
// in memory only, exactly as it does for card 1 normally, and BreadBox writes the
// card crash-safe with a backup when it changed. (The HLE BIOS's "format"
// then does nothing, as it already did for card 1.) Files with a header
// (DexDrive, VGS) stay with the core as before.
#define CORE_CARD_SIZE (128 * 1024)
extern char Mcd1Data[], Mcd2Data[];
void __real_LoadMcd(int mcd, char *str);
static struct {
	char path[PATH_LEN];
	u8 *data;
	u8 *shadow;         // what the SD card holds
 u8 *image;size_t prefix; /* header-bearing cards: reserved complete file, header retained */
	bool on, dirty, locked, pending;   /* pending: named by the core, read once the owner is decided */
	card_trouble_t trouble;
	u64 retry_at;
	card_hist_t hist;
} core_card[2];


/* Its format from the first copy whose size is a card's (the file, else a complete backup after a
 * cut), then the card. Only when no copy can be sized and one could not be read is the card left
 * unread (locked): a guessed format could refuse a good copy. The image is replaced before the
 * format changes (a retry after the file changed); without memory the old one and the lock stay. */
static CARDS_COLD card_load_t core_card_load(typeof(core_card[0]) *c, const char *label)
{
	long sz = -1, n = -1;
	char bak[PATH_LEN + 8];
	snprintf(bak, sizeof(bak), "%s.bak", c->path);
	safe_name_t at = safe_name(c->path, &sz), at_bak = SAFE_NAME_ABSENT;
	size_t prefix = 0;
	if (at == SAFE_NAME_PRESENT && card_size_known(sz))
		prefix = card_prefix((size_t)sz);
	else if ((at_bak = safe_name(bak, &n)) == SAFE_NAME_PRESENT && card_size_known(n))
		prefix = card_prefix((size_t)n);
	else if (at == SAFE_NAME_UNREADABLE || at_bak == SAFE_NAME_UNREADABLE) {
		log_printf("%s %s: could not be read (SD card error)\n", label, c->path);
		return CARD_UNREAD;
	}
	if (prefix != c->prefix || (prefix && !c->image)) {
		u8 *image = prefix ? calloc(1, CORE_CARD_SIZE + prefix) : NULL;
		if (prefix && !image)
			return CARD_UNREAD;
		free(c->image);
		c->image = image;
		c->prefix = prefix;
	}
	card_load_t r = card_load(c->path, c->image ? c->image : c->data, CORE_CARD_SIZE + c->prefix, label);
	if (c->image && (r == CARD_OK || r == CARD_UNSAVED))
		memcpy(c->data, c->image + c->prefix, CORE_CARD_SIZE);
	return r;
}

/* cards_begin ran: the save owner is decided (saveid.c), so a card the core names from then on (a disc
 * change) is read at once; before it, while the core loads, it only waits (core_card_open) */
static bool cards_open;

static CARDS_COLD void core_card_open(int i)
{
	typeof(core_card[0]) *c = &core_card[i];
	c->pending = false;
#if BB_PS1_FOLDERS
	{
		char routed[PATH_LEN];
		int route = ps1_progress_card_route(routed, sizeof(routed), c->path);
		if (route < 0) {   /* no copy of its own in this save slot: the shared file is never opened */
			log_printf("memory card %d: this save slot has no copy of its own of the shared card\n", i + 1);
			c->locked = true;
			c->trouble = CARD_TROUBLE_SLOT;
			return;
		}
		if (route > 0) {
			const char *bg = ps1_progress_card_backup_group(c->path);
			snprintf(c->path, sizeof(c->path), "%s", routed);
			if (bg) {   /* the game's group, the card's own name in it (ps1_card_backup_ext) */
				snprintf(c->hist.group, sizeof(c->hist.group), "%s", bg);
				ps1_card_backup_ext(c->hist.ext, c->path);
			}
		}
	}
#endif
	card_load_t r = core_card_load(c, i ? "memory card 2" : "memory card 1");
	size_t bytes = CORE_CARD_SIZE + c->prefix;
	c->trouble = trouble_of(r);
	c->locked = c->trouble != CARD_TROUBLE_NONE;
	c->dirty = r == CARD_UNSAVED;
	c->shadow = c->prefix && !c->image?NULL:malloc(bytes);
	if (c->shadow)
		memcpy(c->shadow,c->image?c->image:c->data,bytes);
	else { c->locked = true; c->trouble = CARD_TROUBLE_MEMORY; }
	bool can_snapshot = safe_name(c->path, NULL) == SAFE_NAME_PRESENT && !c->locked;
	snapshot_card(2u << i, &c->hist, can_snapshot ? c->shadow : NULL, bytes);
}

BB_MENU_DATA char card_disc_id[12] = "";
/* The file of a card the core names. A "Per disc" card is called after the disc's ID ("SLUS-00402_1.mcd"). Where that
 * ID was read wrong up to 0.9.6, the player's card has the wrong name: it is kept, so this version finds the card and
 * an older one still does after it. A shared card ("pcsx-card1.mcd") has no "_". Takes snprintf's own arguments in its
 * place: __wrap_LoadMcd sits among measured frame code and must keep its size. */
static BB_MENU_CODE __attribute__((noipa)) int core_card_name(char *path, size_t cap, const char *format, const char *named)
{
	const char *leaf = strrchr(named, '/'), *port = leaf ? strchr(leaf, '_') : NULL;
	if (card_disc_id[0] && port)
		return snprintf(path, cap, "%.*s%s%s", (int)(leaf + 1 - named), named, card_disc_id, port);
	return snprintf(path, cap, format, named);
}

__attribute__((optimize("Os"))) void __wrap_LoadMcd(int mcd, char *str)
{
	typeof(core_card[0]) *c = mcd == 1 || mcd == 2 ? &core_card[mcd - 1] : NULL;
	if (c) {
		cards_join_play();
		reserve_card(mcd, 0);
		free(c->shadow);free(c->image);
		memset(c, 0, sizeof(*c));
	}
	if (!c || !str || !*str || !strcmp(str, "none") || strlen(str) >= sizeof(c->path)) {
		__real_LoadMcd(mcd, str);
		return;
	}
	core_card_name(c->path, sizeof(c->path), "%s", str);
	c->data = (u8 *)(mcd == 1 ? Mcd1Data : Mcd2Data);   // the core's empty card until loaded
	card_hist_init(&c->hist, c->path);
	c->on = true;
	if (cards_open)
		core_card_open(mcd - 1);
	else
		c->pending = c->locked = true;   // nothing is written to it before it is read (cards_begin)
	if (c->shadow) reserve_card(mcd, CORE_CARD_SIZE + c->prefix);
	str[0] = 0;               // the core's Config.McdN: memory only from now on
	__real_LoadMcd(mcd, str); // still marks the card as inserted and new (an empty name leaves its data alone)
}

// write the core's cards that changed (now: also right after a failed write);
// true when one was written
static CARDS_COLD bool core_cards_save(bool now)
{
	bool saved = false;
	for (int i = 0; i < 2; i++) {
		typeof(core_card[0]) *c = &core_card[i];
		if (!c->on || c->locked || clip_replay_session)
			continue;
		if (!c->dirty && c->shadow && !memcmp(c->shadow+c->prefix, c->data, CORE_CARD_SIZE))
			continue;
		if (c->dirty && !now && osGetTime() < c->retry_at)
			continue;
		size_t bytes = CORE_CARD_SIZE + c->prefix;
		const char *label = i ? "memory card 2" : "memory card 1";
		if (capture_card(i+1, c->data, c->prefix, bytes, &c->shadow, &c->dirty, &c->retry_at,
			c->path, label, &c->hist)) continue;
		if (c->image) memcpy(c->image + c->prefix, c->data, CORE_CARD_SIZE);
		if (card_write(c->path, c->image ? c->image : c->data, c->shadow, bytes, label, &c->hist, NULL)) {
			c->dirty = false;
			if (c->shadow)
				memcpy(c->shadow+c->prefix, c->data, CORE_CARD_SIZE);
			saved = true;
		} else {
			c->dirty = true;
			c->retry_at = osGetTime() + CARD_RETRY_MS;
		}
	}
	return saved;
}

static BB_MENU_CODE BB_COLD_SIZE void begin_card_history(void)
{
#ifdef __3DS__
 bb_loading_report(800,900,940,false);
#endif
	startup_copies = 0;
	session_accepted = false;
	card_hist_init(&srm_hist, srm_path);
#if BB_PS1_FOLDERS
	const char *group = ps1_progress_active_backup_group();
	if (group && !strncmp(srm_path, BB_PROGRESS_ROOT "/", sizeof(BB_PROGRESS_ROOT))) {
		snprintf(srm_hist.group, sizeof(srm_hist.group), "%s", group);
		ps1_card_backup_ext(srm_hist.ext, srm_path);
	}
#endif
}

CARDS_COLD void cards_begin(const char *srm)
{
	cards_join_play();
	audio_boost_sync();
	// The first call after emu.c plugs the pad into the same port:
	// suppress automatic analog enable before the game reads it (ps1_pad.h).
	ps1_pad_settle();
	ps1_disc_thread_prepare();
	snprintf(srm_path, sizeof(srm_path), "%s", srm);
	begin_card_history();
	cards_open = true;
	if (saveid_unreadable) {
		/* The owner check refuses the start: no card is read, repaired, copied to Backups or
		 * ever written while it ends */
		free(srm_shadow);
		srm_shadow = NULL;
		srm_dirty = false;
		srm_locked = true;
		srm_trouble = CARD_TROUBLE_NONE;
		for (int i = 0; i < 2; i++)
			core_card[i].pending = false;
		return;
	}
	srm_load();
	for (int i = 0; i < 2; i++)
		if (core_card[i].pending)
			core_card_open(i);
	/* Both mandatory shadows must fit before any optional play copy. */
	reserve_card(0, srm_shadow ? retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) : 0);
	for (int i = 0; i < 2; i++)
		reserve_card(i+1, core_card[i].shadow ? CORE_CARD_SIZE + core_card[i].prefix : 0);
}

/* Snapshot the loaded card shadows only once the normal launch has been
 * accepted. Card repair and explicit Restore remain part of card startup. */
BB_MENU_CODE CARDS_COLD void cards_session_started(void)
{
	if (session_accepted) return;
#ifdef __3DS__
 bb_loading_report(920,960,540,false);
#endif
 session_accepted = true;
	u64 t0 = osGetTime();
	if ((startup_copies & 1) && !srm_locked && srm_shadow)
		card_session_copy(&srm_hist, srm_shadow, retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
	for (unsigned i = 0; i < 2; i++) {
		const typeof(core_card[0]) *card = &core_card[i];
		if ((startup_copies & (2u << i)) && card->on && !card->locked && card->shadow)
			card_session_copy(&card->hist, card->shadow, CORE_CARD_SIZE + card->prefix);
	}
	if (startup_copies) log_printf("launch: cards_session mask=%u ms=%u\n", startup_copies, (unsigned)(osGetTime() - t0));
	startup_copies = 0;
}

card_trouble_t cards_trouble(char *label, size_t len)
{
	if (srm_trouble) {
		snprintf(label, len, "%s", srm_path);
		return srm_trouble;
	}
	for (int i = 0; i < 2; i++)
		if (core_card[i].on && core_card[i].trouble) {
			snprintf(label, len, "%s", core_card[i].path);
			return core_card[i].trouble;
		}
	return CARD_TROUBLE_NONE;
}

CARDS_COLD bool cards_retry(void)
{
	cards_join_play();
	void *mem = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	if (srm_trouble && mem && size) {
  if(!srm_shadow)srm_shadow=malloc(size);
  card_load_t r=srm_shadow?card_load(srm_path,mem,size,"memory card"):CARD_UNREAD;
		srm_trouble = trouble_of(r);
		srm_locked = srm_trouble != CARD_TROUBLE_NONE;
		srm_dirty = r == CARD_UNSAVED;
		if (!srm_locked && srm_shadow)   // what the SD card holds now
			memcpy(srm_shadow, mem, size);
	}
	for (int i = 0; i < 2; i++) {
		typeof(core_card[0]) *c = &core_card[i];
		if (!c->on || !c->trouble || c->trouble == CARD_TROUBLE_SLOT)
			continue;
		size_t had = c->prefix;
		card_load_t r = core_card_load(c, i ? "memory card 2" : "memory card 1");
		size_t bytes = CORE_CARD_SIZE + c->prefix;
		if (c->shadow && had != c->prefix) {   // its header was found only now
			free(c->shadow);
			c->shadow = NULL;
		}
		if (!c->shadow)
			c->shadow = malloc(bytes);
		if (!c->shadow)
			r = CARD_UNREAD;
		c->trouble = trouble_of(r);
		c->locked = c->trouble != CARD_TROUBLE_NONE;
		c->dirty = r == CARD_UNSAVED;
		if (!c->locked)   // what the SD card holds now
			memcpy(c->shadow, c->image ? c->image : c->data, bytes);
	}
	char dummy[8];
	return cards_trouble(dummy, sizeof(dummy)) == CARD_TROUBLE_NONE;
}

// The card that could not be read: its file, size and backup group.
static CARDS_COLD bool trouble_card(const char **path, size_t *size, const card_hist_t **h)
{
	if (srm_trouble) {
		*path = srm_path; *size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM); *h = &srm_hist;
		return *size != 0;
	}
	for (int i = 0; i < 2; i++)
		if (core_card[i].on && core_card[i].trouble) {
			*path = core_card[i].path; *size = CORE_CARD_SIZE + core_card[i].prefix; *h = &core_card[i].hist;
			return true;
		}
	return false;
}

// The newest good copy of that card in the save backups (session, day or pinned copies), so a
// damaged card file never looks like lost saves when Backups holds them.
CARDS_COLD bool cards_trouble_backup(hist_entry_t *out)
{
	enum { MAX = 2 * (1 + HIST_CARD_DAYS + HIST_CARD_PINS) };
	const char *path; size_t size; const card_hist_t *h;
	if (!trouble_card(&path, &size, &h) || !h->ext[0])
		return false;
	hist_entry_t *list = malloc(MAX * sizeof(*list));
	int n = list ? HISTORY_LIST_CARD(h->group, h->ext, list, MAX) : 0;
	bool found = false;
	safe_format_t fmt = card_format(size);
	for (int i = 0; i < n && !found; i++) {
		if (strcmp(list[i].ext, h->ext) || list[i].size != (long)size)
			continue;
		safe_info_t info;
		void *copy = safe_load(list[i].path, &fmt, 0, &info);
		if (copy && !info.weak) { *out = list[i]; found = true; }
		free(copy);
	}
	free(list);
	return found;
}

// Put that copy back as the card file (the damaged file is kept as .bad, .bad2...; the copy
// stays in Backups), then read the cards again. Written and read back before the damaged file
// goes (safe_restore): a cut leaves the question or the copy. true: every card loaded now.
CARDS_COLD bool cards_trouble_restore(const hist_entry_t *e)
{
	const char *path; size_t size; const card_hist_t *h;
	if (!trouble_card(&path, &size, &h))
		return false;
	safe_format_t fmt = card_format(size);
	safe_info_t info;
	void *copy = safe_load(e->path, &fmt, 0, &info);
	bool ok = copy && !info.weak && safe_restore(path, &fmt, copy, NULL, NULL);
	free(copy);
	if (!ok) {
		log_printf("memory card %s: could not put back %s\n", path, e->path);
		return false;
	}
	log_printf("memory card %s: put back %s\n", path, e->path);
	return cards_retry();
}

// The player chose to play on. A damaged file: the game gets the empty card
// and its first save keeps the damaged file as .bad. No memory to read it:
// the card stays locked for this session (the file is never written over).
void cards_accept(void)
{
	if (srm_trouble == CARD_TROUBLE_DAMAGED)
		srm_locked = false;
	srm_trouble = CARD_TROUBLE_NONE;
	for (int i = 0; i < 2; i++) {
		if (core_card[i].trouble == CARD_TROUBLE_DAMAGED)
			core_card[i].locked = false;
		if (core_card[i].trouble != CARD_TROUBLE_SLOT)
			core_card[i].trouble = CARD_TROUBLE_NONE;
	}
}

bool cards_check(void)
{
	bool saved = false;
#if defined(__3DS__) || defined(BB_CARD_PLAY_TEST)
	u64 start = card_ticks();
	if (active_batch) {
		if (cards_play_pending()) return false;
		saved = collect_cards();
	}
	capturing = true;
#endif
	saved |= srm_save();
	saved |= core_cards_save(false);
#if defined(__3DS__) || defined(BB_CARD_PLAY_TEST)
	capturing = false;
	if (active_batch) {
		__atomic_store_n(&batch_done, false, __ATOMIC_RELAXED);
		bool queued = bb_later_try(BB_JOB_STATE, run_cards, NULL);
		capture_us = elapsed_us(start);
		if (!queued) {
			run_cards(NULL);
			capture_us = elapsed_us(start);
			saved |= collect_cards();
		}
	}
#endif
	return saved;
}

// leaving the game, sleep, HOME: every card now, failed writes included
static card_write_result cards_write(void)
{
 srm_retry_at = 0;
 bool saved = srm_save();
 saved = core_cards_save(true) || saved;
 return srm_dirty || core_card[0].dirty || core_card[1].dirty ? CARD_WRITE_FAILED :
  saved ? CARD_WRITE_SAVED : CARD_WRITE_CLEAN;
}

#ifdef __3DS__
static bool pause_write_active BB_LATE_BSS, pause_write_done BB_LATE_BSS;
static card_write_result pause_write_result BB_LATE_BSS;

static BB_MENU_CODE void cards_pause_write(void *unused)
{
 (void)unused;
 pause_write_result=cards_write();
 __atomic_store_n(&pause_write_done,true,__ATOMIC_RELEASE);
}

BB_MENU_CODE bool cards_pause_save_start(void)
{
	cards_join_play();
 __atomic_store_n(&pause_write_done,false,__ATOMIC_RELAXED);
 pause_write_active=bb_later_try(BB_JOB_STATE,cards_pause_write,NULL);
 return pause_write_active;
}

BB_MENU_CODE bool cards_pause_save_pending(void)
{
 return pause_write_active && !__atomic_load_n(&pause_write_done,__ATOMIC_ACQUIRE);
}
#endif

card_write_result cards_save_now(void)
{
	cards_join_play();
#ifdef __3DS__
 /* APT hooks run on the same thread as the pause card. Join the queued
  * write before touching either the live cards or the filesystem again. */
 if(pause_write_active){
  if(cards_pause_save_pending())bb_save_settle();
  pause_write_active=false;
  return pause_write_result;
 }
#endif
 return cards_write();
}

#if defined(__3DS__) || defined(BB_PS1_CARD_CLOSE_TEST)
static BB_MENU_CODE void cards_close_write(void *result)
{
 *(card_write_result *)result=cards_save_now();
}
#endif

/* Move reserved shadows to the shell before the core is retired. They become
 * immutable newest bytes; the shared gate owns paths and retry/discard. */
CARDS_COLD card_write_result cards_finalize(void)
{
	cards_join_play();
 card_write_result result;
#if defined(__3DS__) || defined(BB_PS1_CARD_CLOSE_TEST)
 /* The stopped core still owns its card memory while the close worker writes.
  * Preserve the ordinary write when a worker cannot be started. */
 if(!bb_platform_try_close_save(cards_close_write,&result))
#endif
  result=cards_save_now();
 if(srm_dirty && !srm_locked && srm_shadow){
  void *mem=retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
  size_t size=retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
  safe_format_t fmt=card_format(size);
  memcpy(srm_shadow,mem,size);
  int ticket=bb_final_take(srm_path,&fmt,srm_shadow,0,0);
  if(ticket>=0){srm_shadow=NULL;bb_final_defer_failed(ticket);}
  else bb_final_capture_failed();
 }
 for(int i=0;i<2;i++){
  typeof(core_card[0]) *c=&core_card[i];
  if(!c->dirty || c->locked || !c->shadow)continue;
  void *snapshot=c->image?c->image:c->shadow;
  memcpy((u8 *)snapshot+c->prefix,c->data,CORE_CARD_SIZE);safe_format_t fmt=card_format(CORE_CARD_SIZE+c->prefix);
  int ticket=bb_final_take(c->path,&fmt,snapshot,0,0);
  if(ticket>=0){if(c->image)c->image=NULL;else c->shadow=NULL;bb_final_defer_failed(ticket);}
  else bb_final_capture_failed();
 }
 return result;
}

/* The game is over, and with it the disc: the next one starts with no ID of another. In cards_join_play's place in
 * cards_end, which must keep its size (measured code lies behind it). */
static BB_MENU_CODE __attribute__((noipa)) void end_disc(void)
{
	saveid_disc_id[0] = card_disc_id[0] = 0;
	cards_join_play();
}

BB_COLD_SIZE void cards_end(void)
{
	end_disc();
	for (int i = 0; i < 3; i++) reserve_card(i, 0);
	cards_open = false;
#if BB_PS1_FOLDERS
	ps1_progress_clear();
#endif
	free(srm_shadow);
	srm_shadow = NULL;
	srm_path[0] = 0;
	for (int i = 0; i < 2; i++) {
		free(core_card[i].shadow);free(core_card[i].image);
		memset(&core_card[i], 0, sizeof(core_card[i]));
	}
}


// ---------------------------------------------------------------- backups UI

// The cards this game uses: 0 = card 1 (<game>.srm or the core's card 1),
// then the core's card 2. false: no such card.
CARDS_COLD bool cards_backup_group(int i, char *group, size_t glen, char *ext, size_t elen, const char **label)
{
	int k = 0;
	if (srm_path[0] && srm_shadow && !core_card[0].on) {
		if (k++ == i) {
			snprintf(group, glen, "%s", srm_hist.group);
			snprintf(ext, elen, "%s", srm_hist.ext);
			*label = "Memory card 1";
			return true;
		}
	}
	for (int c = 0; c < 2; c++)
		if (core_card[c].on && k++ == i) {
			snprintf(group, glen, "%s", core_card[c].hist.group);
			snprintf(ext, elen, "%s", core_card[c].hist.ext);
			*label = c ? "Memory card 2" : "Memory card 1";
			return true;
		}
	return false;
}

BB_MENU_CODE CARDS_COLD card_list_result cards_list(card_copy_t **out, int *count)
{
	enum { MAX = 2 * (1 + HIST_CARD_DAYS + HIST_CARD_PINS) };
	*out = NULL;
	*count = 0;
	hist_entry_t *list = malloc(MAX * sizeof(*list));
	card_copy_t *rows = list ? malloc(MAX * sizeof(*rows)) : NULL;
	if (!rows) {
		free(list);
		return CARD_LIST_UNAVAILABLE;
	}
	char group[PATH_LEN], ext[16];
	const char *label;
	bool failed = false, read = false;
	for (int c = 0; cards_backup_group(c, group, sizeof(group), ext, sizeof(ext), &label); c++) {
		int n = HISTORY_LIST_CARD(group, ext, list, MAX);
		failed |= n < 0;
		read |= n >= 0;
		for (int i = 0; i < n && *count < MAX; i++)
			if (!strcmp(list[i].ext, ext))
				rows[(*count)++] = (card_copy_t){ list[i], c, label, CARD_SAVES_UNREAD };
	}
	free(list);
	*out = rows;
	return failed ? (read ? CARD_LIST_PARTIAL : CARD_LIST_UNAVAILABLE) : CARD_LIST_READY;
}

// saves on that card as the game has it now (-1: no such card)
CARDS_COLD int cards_saves_now(int i)
{
	int k = 0;
	if (srm_path[0] && srm_shadow && !core_card[0].on && k++ == i)
		return card_saves(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
	for (int c = 0; c < 2; c++)
		if (core_card[c].on && k++ == i)
			return card_saves(core_card[c].data, CORE_CARD_SIZE);
	return -1;
}

static BB_MENU_CODE CARDS_COLD bool card_pin_live(const card_hist_t *h, const void *data, size_t size, const char *spare)
{
	char path[sizeof(((hist_entry_t *)0)->path)];
	safe_format_t fmt = { .size = size };
	if (!history_next(h->group, HIST_CARD_PIN, h->ext, 0, path, sizeof(path)) ||
	    !safe_write(path, &fmt, data, false))
		return false;
	if (!safe_verify(path, data, size)) {
		history_discard(path);
		return false;
	}
	history_added_sparing(h->group, path, spare);
	return true;
}

static BB_MENU_CODE CARDS_COLD void *card_copy_read(const char *path, size_t size)
{
	if (size - card_prefix(size) != CORE_CARD_SIZE) return NULL;
	void *copy = malloc(size);
	if (copy && safe_read_exact(path, copy, size) == SAFE_NAME_PRESENT && card_deep_ok(copy, size))
		return copy;
	free(copy);
	return NULL;
}

BB_MENU_CODE CARDS_COLD int cards_copy_saves(card_copy_t *row)
{
	if (row->saves != CARD_SAVES_UNREAD) return row->saves;
	const hist_entry_t *e = &row->e;
	void *copy = card_copy_read(e->path, e->size);
	row->saves = copy ? card_saves(copy, e->size) : -1;
	free(copy);
	return row->saves;
}

// Put a card copy back: the card as it is now is pinned first, the copy is
// written to the card file and replaces the card in memory. The caller
// restarts the game (games keep their own view of the card's directory).
CARDS_COLD card_restore_result cards_put_back(const hist_entry_t *e)
{
	cards_join_play();
	card_restore_result result = CARD_RESTORE_REFUSED;
	struct {
		const char *path, *label;
		void *mem;
		u8 **shadow;
		bool *dirty, *locked;
		card_hist_t *h;
		size_t size;size_t prefix;u8 *image;
	} t = { 0 };
	if (!strcmp(e->ext, srm_hist.ext) && strstr(e->path, srm_hist.group) && srm_shadow) {
		t = (typeof(t)){ srm_path, "memory card", retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), &srm_shadow,
			&srm_dirty, &srm_locked, &srm_hist, retro_get_memory_size(RETRO_MEMORY_SAVE_RAM),0,NULL };
	}
	for (int c = 0; c < 2 && !t.path; c++)
		if (core_card[c].on && !strcmp(e->ext, core_card[c].hist.ext) && strstr(e->path, core_card[c].hist.group))
			t = (typeof(t)){ core_card[c].path, c ? "memory card 2" : "memory card 1", core_card[c].data,
				&core_card[c].shadow, &core_card[c].dirty, &core_card[c].locked, &core_card[c].hist, CORE_CARD_SIZE+core_card[c].prefix,core_card[c].prefix,core_card[c].image };
	if (!t.path || !t.mem || *t.locked || clip_replay_session)
		goto failed;
	void *copy = card_copy_read(e->path, t.size);
	if (!copy) {
		emu_osd_alert(UI_CARD_COPY_UNREADABLE);
		return CARD_RESTORE_REFUSED;
	}
	u8 *image = t.prefix ? malloc(t.size) : NULL;
	if (image) {
		memcpy(image, t.image, t.prefix);
		memcpy(image + t.prefix, t.mem, t.size - t.prefix);
	}
	bool pinned = (!t.prefix || image) && card_pin_live(t.h, image ? image : t.mem, t.size, e->path);
	free(image);
	if (!pinned) {
		free(copy);
		emu_osd_alert("Could not keep a copy of the memory card as it is now");
		return CARD_RESTORE_REFUSED;
	}
	safe_format_t cf = card_format(t.size);
	bool ok = safe_restore(t.path, &cf, copy, NULL, NULL);
	if (ok) {
		memcpy(t.mem,(u8 *)copy+t.prefix,t.size-t.prefix);
  if(t.image)memcpy(t.image,copy,t.size);
		if (*t.shadow)
			memcpy(*t.shadow, copy, t.size);
		*t.dirty = false;
		log_printf("%s: put back %s\n", t.label, e->path);
	}
	free(copy);
	if (ok) return CARD_RESTORE_DONE;
	result = CARD_RESTORE_WRITE_FAILED;
failed:
	emu_osd_alert("Could not put that memory card back");
	return result;
}
