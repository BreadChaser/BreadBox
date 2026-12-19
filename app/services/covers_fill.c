/* The shelf's wish list (covers_hint) and the background fill that works through it: which cover of the library is
 * fetched next, and the settled/in-flight sets that keep two lanes off one cover. State: covers_core (heap). */
#include "covers_internal.h"
#include "cold_code.h"
BB_MENU_OBJECT;

// ---------------------------------------------------------------- background fill
// The shelf's wish list (covers_hint) is worked through in its order, nearest the selection first: a cover that
// is not on the card is fetched before the player gets to it. Every lane but one takes part, so one stays free
// for the cover the player is waiting for. Caller of each of these holds covers_list_lock.

BB_MENU_CODE void covers_hint_set(const int *games, int n)
{
	if (!covers_hint_list) {
		covers_hint_list = malloc(COVER_HINT_MAX * sizeof(int));
		covers_core->fill_p = calloc(1, sizeof(fill_t));
		if (!covers_hint_list || !fill) {
			free(covers_hint_list);
			free(covers_core->fill_p);
			covers_hint_list = NULL;
			covers_core->fill_p = NULL;
			return;
		}
	}
	if (n > COVER_HINT_MAX) n = COVER_HINT_MAX;
	if (n == covers_hint_n && !memcmp(covers_hint_list, games, n * sizeof(int)))
		return;
	memcpy(covers_hint_list, games, n * sizeof(int));
	covers_hint_n = n;
	covers_hint_gen++;
	LightEvent_Signal(&covers_wake);
}

// forget the session's fill state (the library or the misses changed)
BB_MENU_CODE void covers_fill_clear(void)
{
	covers_hint_n = 0;
	covers_hint_gen++;
	if (fill) {
		free(fill->done);
		fill->done = NULL;
		fill->ndone = fill->cap = fill->cursor = 0;
		fill->exhausted = false;
		fill->hold_until = 0;
	}
}

BB_MENU_CODE void covers_fill_free(void)
{
	covers_fill_reset();
	free(covers_core->fill_p);
	covers_core->fill_p = NULL;
	free(covers_hint_list);
	covers_hint_list = NULL;
}

BB_MENU_CODE static int fill_find(u64 h)
{
	int lo = 0, hi = fill->ndone;
	while (lo < hi) {
		int m = (lo + hi) / 2;
		if (fill->done[m] == h) return m;
		if (fill->done[m] < h) lo = m + 1;
		else hi = m;
	}
	return -1 - lo;
}

BB_MENU_CODE bool covers_fill_settled(u64 hash)
{
	return covers_thumb_find(hash) >= 0 || (fill && fill_find(hash) >= 0);
}

BB_MENU_CODE static void fill_add(u64 h)
{
	int i = fill_find(h);
	if (i >= 0) return;
	i = -1 - i;
	if (fill->ndone == fill->cap) {
		u64 *n = realloc(fill->done, (fill->cap ? fill->cap * 2 : 64) * sizeof(*n));
		if (!n) return;
		fill->done = n;
		fill->cap = fill->cap ? fill->cap * 2 : 64;
	}
	memmove(fill->done + i + 1, fill->done + i, (fill->ndone - i) * sizeof(*fill->done));
	fill->done[i] = h;
	fill->ndone++;
}

// The cover key's hash of a game (what the cache files, the small copies and the in-flight set go by).
BB_MENU_CODE bool covers_key_hash(int id, u64 *h)
{
	cover_record scratch;
	const game_t *g = cover_game(id, &scratch);
	if (!g || !g->cover_key)
		return false;
	*h = covers_name_hash(g->cover_key);
	return true;
}

// true: a lane is already fetching a cover with this key (two games may share one; one fetch, one cache file)
BB_MENU_CODE bool covers_inflight_has(u64 h)
{
	for (int i = 0; h && i < COVER_LANES; i++)
		if (covers_core->inflight[i] == h)
			return true;
	return false;
}

// true: a cover the player asked for lately has no lane yet (state 1, not in its retry wait)
BB_MENU_CODE static bool slot_waiting(void)
{
	u64 now = osGetTime();
	for (int i = 0; i < SLOTS; i++)
		if (covers_slots[i].state == 1 && now >= covers_slots[i].retry_at && !covers_slot_stale(&covers_slots[i]))
			return true;
	return false;
}

// true: a cover slot is waiting for this game or a lane is loading it for the slot (state 1 or 5)
BB_MENU_CODE static bool slot_wants(int game)
{
	for (int i = 0; i < SLOTS; i++)
		if (covers_slots[i].game == game && (covers_slots[i].state == 1 || covers_slots[i].state == 5))
			return true;
	return false;
}

// The next game of the wish list that has no small cover yet: its id, -1 none, -2 look again (the pass is
// done in short steps so the menu's own use of the list lock is never held up for long).
static int covers_fill_pick_collection(int lane,cover_record *record)
 __attribute__((noipa,section(".bb_menu.text.setup_fill_collection")));
static int covers_fill_pick_hint(fill_t *f,int lane,cover_record *record)
 __attribute__((noipa,section(".bb_menu.text.setup_fill_hint")));
BB_MENU_CODE int covers_fill_pick(int lane, cover_record *record)
{
	fill_t *f = fill;
	if (!f || !covers_thumbs_loaded || covers_paused || covers_quit)
		return -1;
	if (sw_nonet) return covers_collection_pick(lane, record);
	u64 now = osGetTime();
	if (now < f->hold_until || now < __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED))
		return -1;
	// a cover the player waits for (one a lane is loading, or one that has no lane yet) has the link and the card to itself
	if (__atomic_load_n(&covers_core->fg_jobs, __ATOMIC_RELAXED) > 0 || slot_waiting())
		return -1;
	int running = covers_spine_loading();
	for (int i = 0; i < COVER_LANES; i++)
		running += f->busy[i] != 0;
	if (running >= (covers_lane_count > 1 ? covers_lane_count - 1 : 1))
		return -1;
	if (f->seen_gen != covers_hint_gen) {
		f->seen_gen = covers_hint_gen;
		f->cursor = 0;
		f->exhausted = false;
	}
	if (f->exhausted) return covers_fill_pick_collection(lane,record);
	return covers_fill_pick_hint(f,lane,record);
}

// the lane's fill job ended. retry: it did not settle (no answer, interrupted): the list is looked at again later.
BB_MENU_CODE void covers_fill_finish(int lane, bool ok, bool retry)
{
	fill_t *f = fill;
	if (!f) return;
	if (ok || !retry)
		fill_add(covers_core->inflight[lane]);
	else {
		f->cursor = 0;
		f->exhausted = false;
		f->hold_until = covers_paused ? 0 : osGetTime() + 15000;   // a stop (Home, a game) is no failure of the network
	}
	f->busy[lane] = 0;
	covers_core->inflight[lane] = 0;
}

static int covers_fill_pick_collection(int lane,cover_record *record)
{
	int game=covers_collection_pick(lane,record);
	if (game>=0) fill->busy[lane]=game+1;
	return game;
}

BB_MENU_CODE void covers_fill_reset(void)
{
	covers_collection_clear();
	covers_fill_clear();
}

static int covers_fill_pick_hint(fill_t *f,int lane,cover_record *record)
{
	for (int n = 0; n < 32 && f->cursor < covers_hint_n; n++, f->cursor++) {
		int id = covers_hint_list[f->cursor];
		u64 h;
		const game_t *entry = cover_game(id, record);
		if (!entry) continue;
		h = covers_name_hash(entry->cover_key);
		if (fill_find(h) >= 0 || covers_thumb_find(h) >= 0 || covers_inflight_has(h) || slot_wants(id))
			continue;
		f->busy[lane] = id + 1;
		covers_core->inflight[lane] = h;
		f->cursor++;
		return id;
	}
	if (f->cursor >= covers_hint_n) {
		f->exhausted = true;
		return __atomic_load_n(&covers_core->collection_enabled,__ATOMIC_RELAXED) ? -2 : -1;
	}
	return -2;
}
