#include "covers_internal.h"
#include "cold_code.h"
#include "box_rows.h"
#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

/* Covers use these same slot states. Spine entries are requested only by the
 * shelf, nearest first, and their textures are created only by the menu. */
#define SPINE_KEEP_FRAMES 12

static void drop_texture(slot_t *s)
{
	if (!s->tex_ok) return;
	covers_core->spine_bytes -= (size_t)s->tex.width * s->tex.height * sizeof(u16);
	C3D_TexDelete(&s->tex);
	s->tex_ok = false;
}

static void drop_slot(spine_slot_t *entry)
{
	slot_t *s = &entry->slot;
	free(s->pixels);
	drop_texture(s);
	memset(entry, 0, sizeof(*entry));
}

/* A drawing needs linear memory the shelf's spine logos hold (an Old 3DS: ~0.9 MB of them on an open shelf). While
 * it is open the top screen draws the shelf from its spine atlases and the bottom the drawing: a logo texture is read
 * only when a spine is painted into a cell. So every finished logo may go, least recently used first, until `want`
 * bytes are free: all or nothing (nothing goes when even all of them would not be enough). Until the drawing lets the
 * memory go (want 0) a painted spine does not ask for its logo again; then they come back, and a launch keeps them.
 * Menu thread, between frames: the last frame may still read one, so the GPU is drained first (only when they go). */
static bool trimmable(const slot_t *s) { return s->tex_ok && s->state == 3 && !s->upgrading; }
static size_t spare_bytes(void)   // what every logo that may go holds (the list locked)
{
	size_t spare = 0;
	for (int i = 0; i < SPINE_SLOT_COUNT; i++) {
		const slot_t *s = &covers_core->spine_slots[i].slot;
		if (trimmable(s)) spare += (size_t)s->tex.width * s->tex.height * sizeof(u16);
	}
	return spare;
}
bool covers_spine_trim(size_t want)
{
	if (!covers_core) return false;
	if (!want) return !(covers_core->spine_trimmed = false);
	if (!covers_core->spine_slots) return false;
	size_t before = linearSpaceFree();
	covers_lock();
	bool enough = before + spare_bytes() >= want;
	LightLock_Unlock(&covers_list_lock);
	if (enough && gspHasGpuRight()) video_gpu_idle();
	covers_lock();
	enough = enough && linearSpaceFree() + spare_bytes() >= want;   // a lane may have taken one meanwhile: still all or nothing
	while (enough && linearSpaceFree() < want) {
		spine_slot_t *victim = NULL;
		for (int i = 0; i < SPINE_SLOT_COUNT; i++) {
			spine_slot_t *next = &covers_core->spine_slots[i];
			if (trimmable(&next->slot) && (!victim || next->slot.last_used < victim->slot.last_used)) victim = next;
		}
		if (!victim) break;
		drop_slot(victim);
		covers_core->spine_trimmed = true;
	}
	LightLock_Unlock(&covers_list_lock);
	log_printf("covers: trim %uK -> %uK (want %uK)\n", (unsigned)(before >> 10), (unsigned)(linearSpaceFree() >> 10), (unsigned)(want >> 10));
	return enough;
}

bool covers_spine_held(void) { return covers_core && covers_core->spine_trimmed; }

void covers_spine_invalidate(void)
{
	spine_slot_t *slots = covers_core->spine_slots;
	if (!slots) return;
	for (int i = 0, n = SPINE_SLOT_COUNT; i < n; i++) {
		slot_t *s = &slots[i].slot;
		free(s->pixels);
		s->pixels = NULL;
		s->state = 0;
		/* The last submitted frame can still reference this texture.
		 * Recycle it at the next synchronized frame start. */
	}
}

void covers_spine_clear(void)
{
	if (!covers_core->spine_slots) return;
	for (int i = 0; i < SPINE_SLOT_COUNT; i++) drop_slot(&covers_core->spine_slots[i]);
	free(covers_core->spine_slots);
	covers_core->spine_slots = NULL;
	covers_core->spine_trimmed = false;   // no logos left to hold back
}

static spine_slot_t *find_slot(int game, unsigned layout)
{
	if (!covers_core->spine_slots) return NULL;
	for (int i = 0; i < SPINE_SLOT_COUNT; i++) {
		spine_slot_t *s = &covers_core->spine_slots[i];
		if (s->slot.state && s->slot.game == game && s->layout == layout) return s;
	}
	return NULL;
}

bool covers_spine_get(int game, unsigned layout, unsigned frame, unsigned rank,
                      C3D_Tex **tex, Tex3DS_SubTexture *sub, u8 *brightness, u8 *publisher, bool *lowres)
{
	*tex = NULL;
	if (!covers_core || sw_nocovers || LightLock_TryLock(&covers_list_lock)) return true;
	covers_core->spine_frame = frame;
	spine_slot_t *entry = find_slot(game, layout);
	if (entry) {
		slot_t *s = &entry->slot;
		s->last_used = frame;
		s->rank = rank;
		if (s->state == 3 && s->tex_ok) {
			*tex = &s->tex;
			/* Region including the one-texel transparent rim. The outline
			 * region begins h+2 rows further down in the same texture. */
			*sub = (Tex3DS_SubTexture){ s->w + 2, s->h + 2, 0, 1,
				(float)(s->w + 2) / s->tex.width, 1 - (float)(s->h + 2) / s->tex.height };
			*brightness = s->brightness;
			*publisher = s->publisher;
			*lowres = s->lowres;
		}
	}
	LightLock_Unlock(&covers_list_lock);
	return entry != NULL;
}

int covers_spine_on_card(int game)
{
	if (!covers_core || sw_nocovers || game < 0) return 0;
	if (LightLock_TryLock(&covers_list_lock)) return -1;   // a lane holds the list: not known this frame
	cover_record record;
	int on = cover_game(game, &record) && record.system && record.system->spine_art ? spine_logo_on_card(&record) : 0;
	LightLock_Unlock(&covers_list_lock);
	return on;
}

int covers_spine_due(int game, unsigned layout)
{
	if (!covers_core || sw_nocovers) return 0;
	if (LightLock_TryLock(&covers_list_lock)) return 1;   // a lane holds the list: ask again next frame
	const spine_slot_t *entry = find_slot(game, layout);
	int due = 1;
	if (entry) {
		const slot_t *s = &entry->slot;
		if (s->state == 3 && s->tex_ok) due = s->lowres ? 3 : 2;
		else if (!(s->state == 2 || ((s->state == 1 || s->state == 5) && s->cache_only))) due = 0;
	}
	LightLock_Unlock(&covers_list_lock);
	return due;
}

/* A new shelf order may still be showing the same release. Reuse the slot,
 * including an active claim, only when its captured path matches completely. */
static spine_slot_t *same_release(int game, const cover_record *record)
{
	for (int i = 0; i < SPINE_SLOT_COUNT; i++) {
		spine_slot_t *entry = &covers_core->spine_slots[i];
		if (entry->slot.state && entry->slot.game == game && covers_spine_matches(entry, record))
			return entry;
	}
	return NULL;
}

static spine_slot_t *replace_slot(unsigned layout, unsigned frame)
{
	spine_slot_t *old = NULL;
	for (int i = 0; i < SPINE_SLOT_COUNT; i++) {
		spine_slot_t *entry = &covers_core->spine_slots[i];
		slot_t *s = &entry->slot;
		if (s->state == 5 || s->upgrading) continue; // lane still owns its claim
		if (!s->state) return entry;
		if (entry->layout == layout && s->last_used == frame) continue;
		if (!old || (entry->layout != layout && old->layout == layout) ||
		    (entry->layout == old->layout && (s->last_used < old->slot.last_used ||
		     (s->last_used == old->slot.last_used && s->rank > old->slot.rank))))
			old = entry;
	}
	return old;
}

void covers_spine_offer(int game, const char *path, unsigned layout, unsigned frame, unsigned rank)
{
	if (!covers_core || sw_nocovers || game < 0 || !path[0] || strlen(path) >= PATH_LEN) return;
	covers_lock();
	covers_core->spine_frame = frame;
	if (!covers_core->spine_slots)
		covers_core->spine_slots = calloc((size_t)SPINE_SLOT_COUNT, sizeof(*covers_core->spine_slots));
	cover_record record;
	bool matched = covers_core->spine_slots && cover_game(game, &record) && !strcmp(path, record.path) &&
	               record.system && (record.system->spine_art || box_library_rows(record.system)) &&
	               strlen(record.key) < sizeof(((spine_slot_t *)0)->key) &&
	               strlen(record.group) < sizeof(((spine_slot_t *)0)->code);
	spine_slot_t *entry = matched ? same_release(game, &record) : NULL;
	bool wake = false;
	if (matched && !entry && (entry = replace_slot(layout, frame))) {
		/* GPU work from the previous frame has finished. Used entries
		 * remain pinned until the end of this frame. */
		drop_slot(entry);
		strcpy(entry->path, record.path);
		strcpy(entry->key, record.key);
		strcpy(entry->code, record.group);
		entry->system = record.system;
		entry->slot.game = game;
		entry->slot.state = 1;
		entry->slot.cache_only = true;
		entry->cover_hash = covers_name_hash(record.key);
		wake = !spine_kept_take(entry);   // the shelf left for the last game had it: no card read
		if (wake) spine_kept_request(entry);   // nothing kept: its system's shelf file, one read
	}
	if (entry) {
		entry->layout = layout;
		entry->slot.rank = rank;
		entry->slot.last_used = frame;
	}

	LightLock_Unlock(&covers_list_lock);
	if (wake) LightEvent_Signal(&covers_wake);
}

static bool cover_pending(int game, u64 now)
{
	for (int i = 0; i < SLOTS; i++) {
		const slot_t *s = &covers_slots[i];
		if (s->game == game && (s->state == 1 || s->state == 5) &&
		    !covers_slot_stale(s) && now >= s->retry_at)
			return true;
	}
	for (int i = 0; fill && i < COVER_LANES; i++)
		if (fill->busy[i] == game + 1) return true;
	return false;
}

/* Called with the list lock, alongside the fill's own active claims. */
int covers_spine_loading(void)
{
	const spine_slot_t *slots = covers_core->spine_slots;
	if (!slots) return 0;
	int count = 0;
	for (int i = 0, n = SPINE_SLOT_COUNT; i < n; i++)
		count += slots[i].slot.state == 5 || slots[i].slot.upgrading;
	return count;
}

BB_MENU_CODE bool covers_spine_progress(bb_cover_totals *out)
{
	if (!covers_core) { *out = (bb_cover_totals){0}; return true; }
	if (LightLock_TryLock(&covers_list_lock)) return false;
	const spine_slot_t *slots = covers_core->spine_slots;
	bb_cover_totals totals = {.planned = slots != NULL,
		.offline = sw_nonet || __atomic_load_n(&covers_core->offline_now, __ATOMIC_RELAXED)};
	for (int i = 0, n = SPINE_SLOT_COUNT; slots && i < n; i++) {
		const slot_t *slot = &slots[i].slot;
		if (slot->game < 0 || !slot->state) continue;
		totals.total++;
		if (slot->state == 2 || slot->state == 3) totals.ready++;
		else if (slot->state == 4 && slot->confirmed_miss) totals.missing++;
		else if (slot->state == 4 && !totals.offline) totals.unverified++;
	}
	*out = totals;
	LightLock_Unlock(&covers_list_lock);
	return true;
}

/* List lock held. Leave one lane available for foreground covers, even when
 * scrolling keeps the queue of local reads full. An active cover already
 * occupies that lane, so local reads may run alongside it. */
int covers_spine_pick(int *game, bool *upgrade, bool cache_only, bool after_cover)
{
	if (!covers_core->spine_slots) return -1;
	// a shelf's file is being read back (asked, filling, or waiting for the frame start): one read, not one each
	if (cache_only && (covers_core->pack_want || covers_core->pack_need || covers_core->pack_read)) return -1;
	int foreground = __atomic_load_n(&covers_core->fg_jobs, __ATOMIC_RELAXED);
	if (!cache_only && foreground) return -1;
	// one lane stays free for a player's cover (none can come while a return waits: then every lane reads spines)
	if (covers_lane_count > 1 && covers_job_allowed(JOB_COVER) && covers_busy_workers - foreground >= covers_lane_count - 1)
		return -1;
	int pick = -1, payloads = 0;
	u64 now = osGetTime();
	for (int i = SLOTS; i < SPINE_SLOT_END; i++) {
		const slot_t *s = cover_slot(i);
		if (s->state == 2 || s->state == 5 || s->upgrading) payloads++;
		bool replace = s->state == 3 && s->lowres && !s->upgrading && !sw_nonet;
		if ((s->state != 1 && !replace) || s->cache_only != cache_only || now < s->retry_at ||
		    covers_core->spine_frame - s->last_used > SPINE_KEEP_FRAMES)
			continue;
		if (pick >= 0 && (s->last_used < cover_slot(pick)->last_used ||
		    (s->last_used == cover_slot(pick)->last_used && s->rank >= cover_slot(pick)->rank)))
			continue;
		if (!cache_only && (cover_pending(s->game, now) ||
		    (after_cover && !covers_fill_settled(cover_spine_slot(i)->cover_hash)))) continue;
		pick = i;
	}
	if (pick < 0 || payloads >= COVER_LANES) return -1;
	*game = cover_slot(pick)->game;
	*upgrade = cover_slot(pick)->state == 3;
	return pick;
}

/* Frame start, list lock held. Retain spines most recently visible or near
 * the selection, and never reclaim a texture pinned by this shelf frame. */
static int make_room(size_t bytes)
{
	for (int step = 0; covers_core->spine_bytes + bytes > SPINE_SLOT_CACHE_BYTES; step++) {
		spine_slot_t *victim = NULL;
		for (int i = 0; i < SPINE_SLOT_COUNT; i++) {
			spine_slot_t *next = &covers_core->spine_slots[i];
			const slot_t *s = &next->slot;
			if (s->state != 3 || s->upgrading || s->last_used == covers_core->spine_frame) continue;
			if (!victim || s->last_used < victim->slot.last_used ||
			    (s->last_used == victim->slot.last_used && s->rank > victim->slot.rank))
				victim = next;
		}
		if (!victim) return -1;
		if (step == 4) return 0;
		drop_slot(victim);
	}
	return 1;
}

void covers_spine_upload(void)
{
	covers_lock();
	covers_core->gpu_released = false;   // a menu frame: the next game's release keeps its shelf again
	spine_kept_settle();
	slot_t *s = NULL;
	spine_slot_t *slots = covers_core->spine_slots;
	for (int i = 0, n = SPINE_SLOT_COUNT; slots && i < n; i++) {
		slot_t *next = &slots[i].slot;
		if (!next->state) drop_texture(next);
		if (next->state != 2) continue;
		if (covers_core->spine_frame - next->last_used > SPINE_KEEP_FRAMES) {
			free(next->pixels);
			next->pixels = NULL;
			drop_texture(next);
			next->state = 0;
			continue;
		}
		if (!s || next->rank < s->rank) s = next;
	}
	if (!s) {
		LightLock_Unlock(&covers_list_lock);
		return;
	}
	drop_texture(s);
	size_t bytes = spine_logo_bytes(s->w, s->h);
	int room = make_room(bytes);
	if (room <= 0) {
		if (room < 0) {
			free(s->pixels);
			s->pixels = NULL;
			s->state = 4;
		}
		LightLock_Unlock(&covers_list_lock);
		return;
	}
	LightLock_Unlock(&covers_list_lock);
	/* A ready slot belongs to the menu until it consumes it. The lane cannot
	 * claim it again while it is ready or uploaded. C3D_TexInit uses linear RAM. */
	unsigned w = spine_logo_extent(s->w + 2), h = spine_logo_extent(2 * (s->h + 2));
	s->tex_ok = bytes && C3D_TexInit(&s->tex, w, h, GPU_RGBA4);
	if (s->tex_ok) {
		covers_core->spine_bytes += bytes;
		C3D_TexSetFilter(&s->tex, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&s->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		memcpy(s->tex.data, s->pixels, bytes);
		GSPGPU_FlushDataCache(s->tex.data, bytes);
	}
	covers_lock();
	free(s->pixels);
	s->pixels = NULL;
	s->state = s->tex_ok ? 3 : 4;
	LightLock_Unlock(&covers_list_lock);
}
