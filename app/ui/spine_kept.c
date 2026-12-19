#include "covers_internal.h"
#include "cold_code.h"
#include <errno.h>
extern bool shelf_scene_launch_settled;
#ifdef __3DS__
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;
#endif

/* The shelf on screen when a game starts, kept so the return needs no card read for it: each visible box's colours
 * (by cover name) and, when it has one, its packed spine logo (by release identity: key, path, product code).
 *
 * - Made at launch (covers_spine_keep, from covers_release_gpu, before the shelf is released) on the main heap, at most
 *   SPINE_KEPT_BYTES of logos. No card access. Its ONE linear block is made only by covers_kept_shelf_seat, at the end
 *   of the menu's release, once all of the menu's linear memory is free: at the lowest free address, where it splits
 *   nothing (Old 3DS, 112 games, a block made while the menu held its memory: the largest free block was 3.3 MB of
 *   10.4 MB and PlayStation's 4 MB texture was refused; a full Library had 270 K free and refused the block itself).
 *   The heap copy never outlives the menu's release; covers_spine_kept is only ever a linear block.
 * - After the game the main lane writes it to covers/<system>/spines.pk (no write on the launch path), so a later
 *   session that starts with Home Continue finds the shelf its game returns to: a return with nothing kept reads that
 *   file back once (spine_kept_request) into the same kind of block; per-spine card reads wait for it.
 * - An entry's logo is used only for the exact release and only while the card listing still has that logo file; its
 *   colours only for the same cover name. Anything not in the block (another page, a rejected entry, a damaged or old
 *   file) falls back to the per-spine path. The block goes once the return has taken everything, or 5 s after its
 *   first use; never while its file is still to be written. */
#define SPINE_KEPT_MAX 32
#define SPINE_KEPT_BYTES (512 * 1024)
#define PACK_MAGIC 0x324b5053u   /* SPK2 */
#define PACK_VERSION 2
#if defined(KEPT_ALLOC)   /* a host check brings its own (tests/app/covers) */
#elif defined(__3DS__)
#define KEPT_ALLOC(n) linearAlloc(n)
#define KEPT_FREE(p) linearFree(p)
#else
#define KEPT_ALLOC(n) malloc(n)
#define KEPT_FREE(p) free(p)
#endif
typedef struct { u32 magic, version, n, bytes; char system[16]; } pack_head;

static void kept_drop(void)
{
	if (covers_spine_kept) KEPT_FREE(covers_spine_kept);
	covers_spine_kept = NULL;
	free(covers_core->spine_kept_heap);   // a keep whose release never reached the seat
	covers_core->spine_kept_heap = NULL;
}

// The kept block and every read-back block (main thread, lanes stopped or not holding a block). List lock held.
void covers_spine_kept_free(void)
{
	if (!covers_core) return;
	kept_drop();
	struct spine_kept **held[] = { &covers_core->pack_read, &covers_core->pack_block, &covers_core->pack_drop };
	for (unsigned i = 0; i < sizeof(held) / sizeof(*held); i++) {
		if (*held[i]) KEPT_FREE(*held[i]);
		*held[i] = NULL;
	}
	covers_core->pack_need = 0;
}

static size_t kept_head(int n) { return sizeof(spine_kept) + (size_t)n * sizeof(spine_kept_entry); }
static u8 *kept_data_n(spine_kept *k, int n) { return (u8 *)k + kept_head(n); }
static u8 *kept_data(spine_kept *k) { return kept_data_n(k, k->n); }

static int system_index(const bb_system_t *s)
{
	for (unsigned i = 0; i < bb_system_count && i < 32; i++) if (bb_systems[i] == s) return (int)i;
	return -1;
}

void spine_kept_path(const char *system, char *out, size_t cap)
{
	snprintf(out, cap, BBP_SHELF_PACK_FMT, system);
}

static spine_kept_entry *entry_by_key(spine_kept_entry *e, int n, u64 key)
{
	for (int i = 0; i < n; i++) if (e[i].key == key) return &e[i];
	return NULL;
}

/* The shelf as it is now, into one block. game: a launch (list lock held, before the textures are freed; this frees
 * them, the block is used by the return and written after the game). !game: a settled shelf left for Home: the
 * textures stay, the block is only written (a later Home Continue finds the file) and goes at the next frame. */
static void spine_keep(bool game)
{
	if (!game && covers_spine_kept && covers_spine_kept->note && !covers_spine_kept->write) kept_drop();   // an older note, written
	if (!game && (covers_spine_kept || covers_core->pack_want || covers_core->pack_read || covers_core->pack_need)) return;
	if (game) {
		covers_spine_kept_free();
		covers_core->pack_tried = 0;
		covers_core->pack_want = NULL;
	}
	spine_kept_entry e[SPINE_KEPT_MAX];
	const u8 *from[SPINE_KEPT_MAX];
	int n = 0, logos = 0;
	u32 bytes = 0;
	const bb_system_t *sys = NULL;
	spine_kept_color colors[SPINE_KEPT_MAX];
	int games[SPINE_KEPT_MAX];   // each entry's game: a box's colour and its logo meet in one entry by game
	int ncolors = shelf_scene_keep_colors(colors, SPINE_KEPT_MAX, &sys);
	for (int i = 0; i < ncolors && n < SPINE_KEPT_MAX; i++) {
		e[n] = (spine_kept_entry){ .key = colors[i].key, .color = colors[i].color, .accent = colors[i].accent,
		                           .flags = SPINE_KEPT_COLOR | (colors[i].nocover ? SPINE_KEPT_NOCOVER : 0) };
		games[n] = colors[i].game;
		from[n++] = NULL;
	}
	int nslots = SPINE_SLOT_COUNT;
	if (nslots > (int)BB_ART_SPINE_SLOTS_MAX) nslots = (int)BB_ART_SPINE_SLOTS_MAX;
	bool used[BB_ART_SPINE_SLOTS_MAX] = { false };
	while (covers_core->spine_slots && logos < SPINE_KEPT_MAX) {   // the most recently shown first
		int pick = -1;
		for (int i = 0; i < nslots; i++) {
			const slot_t *t = &covers_core->spine_slots[i].slot;
			if (used[i] || t->state != 3 || !t->tex_ok) continue;
			if (pick < 0 || t->last_used > covers_core->spine_slots[pick].slot.last_used) pick = i;
		}
		if (pick < 0) break;
		used[pick] = true;
		const spine_slot_t *slot = &covers_core->spine_slots[pick];
		const slot_t *s = &slot->slot;
		if (!sys || slot->system != sys) continue;   // that shelf's logos only (the index is stopped at a launch)
		u32 size = spine_logo_bytes(s->w, s->h);
		if (!size || bytes + size > SPINE_KEPT_BYTES) continue;
		spine_kept_entry *at = NULL;
		for (int j = 0; j < n && !at; j++) if (games[j] == s->game) at = &e[j];
		if (!at) {
			if (n == SPINE_KEPT_MAX) continue;
			at = &e[n];
			*at = (spine_kept_entry){ .key = slot->cover_hash };
			games[n] = s->game;
			from[n++] = NULL;
		}
		if (at->flags & SPINE_KEPT_LOGO) continue;   // one logo per game (two slots of one release)
		at->id = spine_logo_identity(slot->key, slot->path, slot->code);
		at->w = s->w;
		at->h = s->h;
		at->light = s->brightness;
		at->publisher = s->publisher;
		at->flags |= SPINE_KEPT_LOGO | (s->lowres ? SPINE_KEPT_LOWRES : 0);
		at->offset = bytes;
		from[at - e] = s->tex.data;
		bytes += size;
		logos++;
	}
	if (!n) {
		if (game) covers_spine_clear();
		return;
	}
	/* A note (Home: the textures stay) goes straight into its linear block, to be written; a launch's stays on the
	 * heap until the menu's release ends (covers_kept_shelf_seat makes its linear block then). */
	size_t size = kept_head(n) + bytes;
	spine_kept *k = game ? malloc(size) : sys ? KEPT_ALLOC(size) : NULL;
	if (k) {
		*k = (spine_kept){ .n = n, .logos = logos, .bytes = bytes, .sys = sys, .write = sys && (!game || shelf_scene_launch_settled), .note = !game, .launch = game,
		                   .first_offer = game ? 0 : osGetTime() };
		memcpy(k->e, e, n * sizeof(*e));
		for (int i = 0; i < n; i++)
			if (from[i]) memcpy(kept_data(k) + e[i].offset, from[i], spine_logo_bytes(e[i].w, e[i].h));
	}
	if (!game) {
		if (k) { covers_spine_kept = k; LightEvent_Signal(&covers_wake); }
		return;
	}
	if (!k) log_printf("shelf: kept %u B %s\n", (unsigned)size, "dropped");
	covers_spine_clear();
	covers_core->spine_kept_heap = k;
}

void covers_spine_keep(void) { spine_keep(true); }

/* A game start, after the menu released its linear memory (bb_platform_release_menu; the lanes are paused, no menu
 * frame runs, nothing reads the block before the return): the kept shelf's heap copy becomes its one linear block, at
 * the lowest free address that holds it, which is the start of a free run: no run is split. A launch right after
 * another (no menu frame between, so no new keep) takes the last launch's block through the heap the same way. The
 * kept shelf only saves card reads at the return, so a refusal drops it (logged): a game that cannot start is worse. */
void covers_kept_shelf_seat(void)
{
	if (!covers_core) return;
	covers_lock();
	spine_kept *heap = covers_core->spine_kept_heap, *old = covers_spine_kept, *k = NULL;
	covers_core->spine_kept_heap = covers_spine_kept = NULL;
	spine_kept *from = heap ? heap : old;
	if (from) {
		size_t size = kept_head(from->n) + from->bytes;
		if (!heap && (heap = malloc(size))) memcpy(heap, old, size);
		if (old) KEPT_FREE(old);
		if (heap && (k = KEPT_ALLOC(size))) memcpy(k, heap, size);
		free(heap);
		covers_spine_kept = k;
		log_printf("shelf: kept %u B %s\n", (unsigned)size, k ? "seated" : "dropped");
	}
	LightLock_Unlock(&covers_list_lock);
}

/* Launch drain stopped the lanes. Leave the archived shelf available on SD. */
BB_MENU_CODE bool covers_kept_shelf_release(void)
{
 if(!covers_core)return false;
 covers_lock();
 bool kept=covers_spine_kept!=NULL;
 if(kept)kept_drop();
 LightLock_Unlock(&covers_list_lock);
 return kept;
}

// Menu thread: the Library is left for Home with its shelf drawn: that shelf's file is written (main lane).
void covers_spine_note_shelf(void)
{
	if (!covers_core || sw_nocovers) return;
	covers_lock();
	spine_keep(false);
	LightLock_Unlock(&covers_list_lock);
}

// A slot made for a release the kept shelf had: its logo straight from the block (state 2, uploaded at the next
// frame), no card read. List lock held.
bool spine_kept_take(spine_slot_t *slot)
{
	spine_kept *k = covers_spine_kept;
	if (!k) return false;
	if (!k->first_offer) k->first_offer = osGetTime();
	u64 id = spine_logo_identity(slot->key, slot->path, slot->code);
	for (int i = 0; i < k->n; i++) {
		spine_kept_entry *e = &k->e[i];
		if (!(e->flags & SPINE_KEPT_LOGO) || e->id != id) continue;
		u32 size = spine_logo_bytes(e->w, e->h);
		u8 *pixels = malloc(size);   // a temporary, freed at its upload
		if (!pixels) return false;
		memcpy(pixels, kept_data(k) + e->offset, size);
		slot_t *s = &slot->slot;
		s->pixels = pixels;
		s->w = e->w;
		s->h = e->h;
		s->brightness = e->light;
		s->publisher = e->publisher;
		s->lowres = e->flags & SPINE_KEPT_LOWRES;
		s->cache_only = false;
		s->state = 2;
		if (!(e->flags & SPINE_KEPT_TAKEN)) { e->flags |= SPINE_KEPT_TAKEN; k->taken++; }
		return true;
	}
	return false;
}

// A covered return to sys's shelf has the shelf kept at its launch (not a file read back, not a Home Continue):
// its colours are the visible spines' own, so the return need not wait for the library worker's colour read.
bool covers_spine_kept_for(const bb_system_t *sys)
{
	// main thread, which alone sets or frees the kept block (lanes only read it, under the list lock): no lock
	const spine_kept *k = covers_core ? covers_spine_kept : NULL;   // (no covers_core with the covers off)
	return k && k->launch && k->sys == sys;   // (Favorites: no system on either side, its kept colours too)
}

bool covers_spine_kept_color(const char *key, u32 *color, u32 *accent, bool *nocover)
{
	if (!covers_core || sw_nocovers || !key[0] || LightLock_TryLock(&covers_list_lock)) return false;
	spine_kept *k = covers_spine_kept;
	spine_kept_entry *e = k ? entry_by_key(k->e, k->n, covers_name_hash(key)) : NULL;
	bool found = e && (e->flags & SPINE_KEPT_COLOR);
	if (found) {
		*color = e->color;
		*accent = e->accent;
		*nocover = e->flags & SPINE_KEPT_NOCOVER;
		if (!k->first_offer) k->first_offer = osGetTime();
	}
	LightLock_Unlock(&covers_list_lock);
	return found;
}

// A rescan (Hold Y): every system's file goes, so nothing from before it comes back from the card. Lanes stopped.
void covers_spine_files_forget(void)
{
	char path[PATH_LEN], other[PATH_LEN + 8];
	for (unsigned i = 0; i < bb_system_count; i++) {
		spine_kept_path(bb_systems[i]->id, path, sizeof(path));
		snprintf(other, sizeof(other), "%s.bak", path);   // first: safe_recover would put it back in place of the file
		remove(other);
		remove(path);
	}
}

// A system's file is read back once since the last game (the main lane, first in its order). List lock held.
static void request_system(const bb_system_t *sys)
{
	int i = sys ? system_index(sys) : -1;
	if (i < 0 || covers_spine_kept || covers_core->pack_read || covers_core->pack_need || covers_core->pack_want || (covers_core->pack_tried & (1u << i)))
		return;
	covers_core->pack_tried |= 1u << i;
	covers_core->pack_want = sys;
}

// A new slot found nothing kept.
void spine_kept_request(const spine_slot_t *slot)
{
	cover_record r;
	request_system(cover_game(slot->slot.game, &r) ? r.system : NULL);
}

// A covered return to sys's shelf begins: its file before any spine is even offered.
void covers_spine_return(const bb_system_t *sys)
{
	if (!covers_core || sw_nocovers || !sys) return;
	covers_lock();
	covers_core->priming_sys = sys;   // the only system the waiting lanes work for
	request_system(sys);
	LightLock_Unlock(&covers_list_lock);
}

// The header and entries of a system's file, checked (magic, version, system, counts, each logo inside the data).
static bool read_head(FILE *f, const bb_system_t *sys, pack_head *h, spine_kept_entry *e, int *logos)
{
	if (fread(h, sizeof(*h), 1, f) != 1 || h->magic != PACK_MAGIC || h->version != PACK_VERSION || !h->n ||
	    h->n > SPINE_KEPT_MAX || h->bytes > SPINE_KEPT_BYTES || strncmp(h->system, sys->id, sizeof(h->system)) ||
	    fread(e, sizeof(*e), h->n, f) != h->n)
		return false;
	*logos = 0;
	for (u32 i = 0; i < h->n; i++) {
		e[i].flags &= SPINE_KEPT_COLOR | SPINE_KEPT_NOCOVER | SPINE_KEPT_LOGO | SPINE_KEPT_LOWRES;
		if (!(e[i].flags & SPINE_KEPT_LOGO)) continue;
		u32 size = spine_logo_bytes(e[i].w, e[i].h);
		if (!size || e[i].offset > h->bytes || size > h->bytes - e[i].offset) return false;
		(*logos)++;
	}
	return true;
}

// A linear block of n bytes from the main thread (asked here, made at its next frame start). NULL: refused, or
// the covers paused or stopped meanwhile. Waits at most READ_WAIT_MS (any menu frame makes it).
#define READ_WAIT_MS 600
static spine_kept *block_from_main(u32 n)
{
	for (u64 end = osGetTime() + READ_WAIT_MS;;) {   // a block handed back earlier is freed by the main thread first
		covers_lock();
		bool clear = !covers_core->pack_drop || covers_paused || covers_quit || osGetTime() > end;
		if (!covers_core->pack_drop) covers_core->pack_need = n;
		LightLock_Unlock(&covers_list_lock);
		if (clear) break;
		svcSleepThread(2000000LL);
	}
	for (u64 end = osGetTime() + READ_WAIT_MS;;) {
		covers_lock();
		spine_kept *b = covers_core->pack_block;
		bool give_up = !b && (!covers_core->pack_need || covers_paused || covers_quit || osGetTime() > end);
		if (b || give_up) {
			covers_core->pack_block = NULL;
			covers_core->pack_need = 0;
		}
		LightLock_Unlock(&covers_list_lock);
		if (b || give_up) return b;
		svcSleepThread(2000000LL);
	}
}

/* Main lane: a system's file read back with no main-heap copy (header and entries on this stack, the logos straight
 * into a linear block the main thread made). Checked as a whole (header, version, system, sizes, nothing past the
 * end) and entry by entry (a logo the card listing no longer has is dropped; its colours stay). The block goes back
 * to the main thread: pack_read (good) or pack_drop (bad). false: no usable file. */
bool spine_kept_read(const bb_system_t *sys)
{
	char path[PATH_LEN];
	spine_kept_path(sys->id, path, sizeof(path));
	FILE *f = safe_text_open(path, sizeof(pack_head) + SPINE_KEPT_MAX * sizeof(spine_kept_entry) + SPINE_KEPT_BYTES);
	if (!f) return false;
	pack_head h;
	spine_kept_entry e[SPINE_KEPT_MAX];
	int logos = 0;
	spine_kept *k = read_head(f, sys, &h, e, &logos) ? block_from_main(kept_head(h.n) + h.bytes) : NULL;
	bool ok = k && (!h.bytes || fread(kept_data_n(k, h.n), 1, h.bytes, f) == h.bytes) && fgetc(f) == EOF && !ferror(f);
	fclose(f);
	if (!k) return false;
	covers_lock();
	if (ok) {
		*k = (spine_kept){ .n = h.n, .logos = logos, .bytes = h.bytes, .sys = sys };
		memcpy(k->e, e, h.n * sizeof(*e));
		for (int i = 0; i < k->n; i++)
			if ((k->e[i].flags & SPINE_KEPT_LOGO) && spine_logo_known_absent(k->e[i].id)) {
				k->e[i].flags &= ~SPINE_KEPT_LOGO;
				k->logos--;
			}
	}
	ok = ok && !covers_paused && !covers_core->pack_read;
	if (ok) covers_core->pack_read = k;   // adopted at the next frame start
	else covers_core->pack_drop = k;   // empty here (block_from_main waited for it): freed by the main thread
	LightLock_Unlock(&covers_list_lock);
	return ok;
}

// The kept block as its file, streamed from linear memory: header and entries from this stack, the logos as they are.
static bool write_kept(spine_kept *k, const pack_head *h, const spine_kept_entry *e, const char *path)
{
	// a system's folder can be missing (PlayStation covers live one level up; a first Game Boy): made first. A file
	// that cannot be made is dropped (one try, logged by the caller), never retried
	FILE *f = covers_folder_for(path) ? safe_begin(path) : NULL;
	if (!f) return false;
	bool ok = fwrite(h, sizeof(*h), 1, f) == 1 && fwrite(e, sizeof(*e), h->n, f) == h->n &&
	          (!h->bytes || fwrite(kept_data(k), 1, h->bytes, f) == h->bytes);
	return safe_finish(f, path, ok);
}

// List lock held: a return asked for a system's file / the kept shelf's file is still to be written.
bool spine_pack_wants_read(void) { return covers_core->pack_want != NULL; }
bool spine_pack_wants_write(void) { return !covers_core->pack_want && covers_spine_kept && covers_spine_kept->write; }

// A claimed JOB_SHELF_READ (lane_claim): the asked system's file, read back into a linear block.
void spine_pack_read(void)
{
	covers_lock();
	const bb_system_t *want = covers_core->pack_want;
	LightLock_Unlock(&covers_list_lock);
	bool adopted = want && spine_kept_read(want);
	covers_lock();
	if (covers_core->pack_want == want) covers_core->pack_want = NULL;
	// no file during a waiting return: the next frame asks for its colours (held while the file could have them) before
	// any lane can start on anything else, such as the card listing
	if (!adopted && __atomic_load_n(&covers_core->priming, __ATOMIC_ACQUIRE))
		__atomic_store_n(&covers_core->offers_ready, false, __ATOMIC_RELEASE);
	LightLock_Unlock(&covers_list_lock);
}

// A claimed JOB_SHELF_WRITE: the kept shelf as its file, from its block as it is (pinned by its write flag until the
// file is written, so nothing is copied to the main heap; header and entries from this stack).
/* The file already on the card is kept only when it holds more of this same shelf: every entry of the block is in it,
 * the block brings no new or changed colour or logo, and the file has a colour or logo the block lacks on those same
 * entries (a look of the shelf with fewer things loaded). Entries the block does not have (boxes scrolled away, a
 * game since removed) never count. A file whose size is not what its header says is never kept. */
static bool fuller_on_card(const char *path, const bb_system_t *sys, const spine_kept_entry *e, int n)
{
	FILE *f = safe_text_open(path, sizeof(pack_head) + SPINE_KEPT_MAX * sizeof(spine_kept_entry) + SPINE_KEPT_BYTES);
	if (!f) return false;
	pack_head h;
	spine_kept_entry old[SPINE_KEPT_MAX];
	int old_logos = 0;
	struct stat st;
	bool whole = read_head(f, sys, &h, old, &old_logos) && !fstat(fileno(f), &st) &&
	             (u64)st.st_size == sizeof(pack_head) + (u64)h.n * sizeof(spine_kept_entry) + h.bytes;
	fclose(f);
	if (!whole) return false;
	bool more = false;
	for (int i = 0; i < n; i++) {
		const spine_kept_entry *o = NULL;
		for (u32 j = 0; j < h.n && !o; j++) if (old[j].key == e[i].key) o = &old[j];
		if (!o) return false;   // a box the file does not have
		bool colour = e[i].flags & SPINE_KEPT_COLOR, old_colour = o->flags & SPINE_KEPT_COLOR;
		bool logo = e[i].flags & SPINE_KEPT_LOGO, old_logo = o->flags & SPINE_KEPT_LOGO;
		if (colour && (!old_colour || o->color != e[i].color || o->accent != e[i].accent)) return false;   // new / changed
		if (logo && (!old_logo || o->id != e[i].id || o->w != e[i].w || o->h != e[i].h)) return false;
		more |= (old_colour && !colour) || (old_logo && !logo);
	}
	return more;
}

void spine_pack_write(void)
{
	covers_lock();
	spine_kept *k = covers_spine_kept;
	bool write = k && k->write;
	pack_head h = { 0 };
	spine_kept_entry e[SPINE_KEPT_MAX];
	char path[PATH_LEN];
	if (write) {
		h = (pack_head){ PACK_MAGIC, PACK_VERSION, k->n, k->bytes, "" };
		snprintf(h.system, sizeof(h.system), "%s", k->sys->id);
		memcpy(e, k->e, k->n * sizeof(*e));
		for (int i = 0; i < k->n; i++) e[i].flags &= ~SPINE_KEPT_TAKEN;
		spine_kept_path(k->sys->id, path, sizeof(path));
	}
	LightLock_Unlock(&covers_list_lock);
	if (!write) return;
	// one line per file: "wrote", "kept card's" (the fuller one there), or "NOT written" (dropped)
	const char *what = fuller_on_card(path, k->sys, e, (int)h.n) ? "kept card's" : write_kept(k, &h, e, path) ? "wrote" : "NOT written";
	log_printf("shelf file %s: %s %d entries, %d logos\n", h.system, what, (int)h.n, k->logos);
	covers_lock();
	k->write = false;   // one try: a failed write leaves the old file (or none)
	LightLock_Unlock(&covers_list_lock);
}


// Frame start, list lock held: the read-back's linear block (made, adopted or freed here, on the thread that owns
// the linear allocator); the kept block goes once written and taken, or 5 s after it was first usable.
void spine_kept_settle(void)
{
	if (covers_core->pack_drop) { KEPT_FREE(covers_core->pack_drop); covers_core->pack_drop = NULL; }
	if (covers_core->pack_need && !covers_core->pack_block) {
		covers_core->pack_block = KEPT_ALLOC(covers_core->pack_need);
		if (!covers_core->pack_block) covers_core->pack_need = 0;   // refused: the lane goes on without it
	}
	spine_kept *read = covers_core->pack_read;
	if (read) {
		covers_core->pack_read = NULL;
		if (covers_spine_kept) KEPT_FREE(read);
		else {
			log_printf("shelf file %s: %s %d entries, %d logos\n", read->sys ? read->sys->id : "?", "adopted", read->n, read->logos);
			covers_spine_kept = read;
			for (int i = 0; i < COLOR_WANTS; i++)   // asked before the file came: asked again next frame if still colourless
				if (covers_core->color_want[i].state == 1) covers_core->color_want[i].state = 0;
			for (int i = 0; covers_core->spine_slots && i < SPINE_SLOT_COUNT; i++) {   // the spines waiting for it
				spine_slot_t *slot = &covers_core->spine_slots[i];
				if (slot->slot.state == 1 && slot->slot.cache_only) spine_kept_take(slot);
			}
		}
	}
	spine_kept *k = covers_spine_kept;
	if (!k || k->write) return;
	if (k->note) { kept_drop(); return; }   // only there to be written: it goes at the first frame after
	if (!k->first_offer) k->first_offer = osGetTime();   // nothing asks for it (Home, a shelf without logos): it still goes
	bool colors = false;
	for (int i = 0; i < k->n && !colors; i++) colors = k->e[i].flags & SPINE_KEPT_COLOR;
	if ((k->logos && k->taken == k->logos && !colors) || osGetTime() - k->first_offer > 5000)
		kept_drop();
}
