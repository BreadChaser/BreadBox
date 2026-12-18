#include "covers_internal.h"
#include "box_fallback.h"
#include "cold_code.h"
#include "covers_activity.h"
#ifdef BB_RESIDENT_COVER_WORKER
#include "covers_worker_ports.h"
#else
#define COVER_WORKER_REQUIRE_IO(result) ((void)0)
#define COVERS_WORKER_SECTION(name) __attribute__((section(".bb_menu.text." name)))
#endif
/* Keep the cover worker's strings with its code to leave constant gaps for UI fixtures. */
BB_MENU_OBJECT_TEXT_CONST;
#ifdef BB_COVER_MULTIDB
/* Game Boy builds only: the candidate list for systems with several databases; in the layout's gaps, so the shipping
 * string pool stays as it is. "id|N/name" asks for the N-th database (download() reads it). */
BB_MENU_CONST static const char multidb_candidate[]="%s|%d/%.230s";
/* Its own copy: a literal here would come first in this file's string pool and reorder the shipping pool. */
BB_MENU_CONST static const char multidb_first[]="%s/%.230s";
BB_MENU_CODE static int multidb_candidates(char (*cand)[BOXART_NAME],const char *id,const char *name,const char *cover_db)
{
 int n=(int)covers_database_count(cover_db);if(n<1)n=1;if(n>BOXART_MAX_CANDIDATES)n=BOXART_MAX_CANDIDATES;
 for(int i=0;i<n;i++){if(i)snprintf(cand[i],BOXART_NAME,multidb_candidate,id,i,name);else snprintf(cand[i],BOXART_NAME,multidb_first,id,name);}
 return n;
}
#endif
#ifndef BB_RESIDENT_COVER_WORKER
BB_MENU_CODE __attribute__((noipa)) size_t write_transfer_chunk(void *p, size_t sz, size_t n, void *ud);
#endif

static void thumb_make(const char *key, const cover_t *c, bool replace)
{
	u64 k = covers_name_hash(key);
	covers_lock();
	bool have = covers_thumb_find(k) >= 0;
	LightLock_Unlock(&covers_list_lock);
	if (have && !replace)
		return;
	thumb_t *t = malloc(sizeof(*t));
	if (!t)
		return;
	int tw, th;
	covers_thumb(c->data, c->w, c->h, t->px, &tw, &th);
	t->key = k;
	t->w = c->w;
	t->h = c->h;
	t->zero = 0;
	covers_lock();
	if (covers_thumb_insert(t)) {
		if (!covers_thumbs_dirty) covers_thumbs_dirty_at = osGetTime();
		covers_thumbs_dirty = true;
		for (int i = 0; i < TSLOTS; i++) {
   cover_record scratch; const game_t *g=cover_game(covers_tslots[i].game,&scratch);
   if (g && covers_name_hash(g->cover_key)==k) covers_tslots[i].game=-1;
  }
	} else free(t);
	LightLock_Unlock(&covers_list_lock);
	__atomic_add_fetch(&covers_thumb_made, 1, __ATOMIC_RELAXED);
}

/* Implemented in modules/resident/covers_storage_migrate.c (compiled alongside this worker). */
static bool read_legacy(const char *path, cover_t *c);
static bool read_cv2_or_legacy(const char *key, const char *path, cover_t *c);
static bool storage_migrate_due(void);
static void covers_storage_migrate_work(void);

// ---------------------------------------------------------------- download

// Stage the compressed file on SD rather than retaining another 0.5 MiB in
// Old 3DS's small library heap while TLS and decoded covers are resident.
#ifndef BB_RESIDENT_COVER_WORKER
size_t write_transfer_chunk(void *p, size_t sz, size_t n, void *ud)
{
	cover_file_t *m = ud;
	if (sz && n > (m->limit - m->len) / sz) { m->full = true; return 0; }
	size_t add = sz * n;
	size_t wrote = fwrite(p, 1, add, m->file);
	m->len += wrote;
	return wrote;
}
#endif

static size_t on_data(void *p, size_t sz, size_t n, void *ud)
{
	// Stop before another SD write even when curl has buffered the next chunk.
	if (covers_paused || covers_quit) return 0;
	return write_transfer_progress(p,sz,n,ud);
}

// close one lane's connection (the caller holds its lock). The extra lanes also give their curl handle back:
// the menu's heap is small on the Old 3DS and they are only needed while covers come.
void covers_lane_close(cover_lane *l)
{
 COVER_WORKER_REQUIRE_IO();
	if (l->multi)
		curl_multi_cleanup(l->multi);
	l->multi = NULL;
	if (l->index && l->easy) {
		curl_easy_cleanup(l->easy);
		l->easy = NULL;
	}
	__atomic_store_n(&l->open, false, __ATOMIC_RELEASE);
}
// close one lane's connection AND free its curl handle, whichever lane (the caller holds its lock): a game starts
void covers_lane_free(cover_lane *l)
{
 COVER_WORKER_REQUIRE_IO();
	covers_lane_close(l);
	if (l->easy)
		curl_easy_cleanup(l->easy);
	l->easy = NULL;
}
// caller holds net_lock
static int transfer_progress(void *lane_p, curl_off_t total, curl_off_t now,
                             curl_off_t up_total, curl_off_t up_now)
{
	(void)total; (void)now; (void)up_total; (void)up_now;
	cover_lane *l = lane_p;
	if (covers_quit || covers_paused)
		return 1;
	if (!l)
		return 0;
	// a transfer for a box he has scrolled past ends, so its lane is free for the one he is on
	return __atomic_load_n(&l->abandon, __ATOMIC_RELAXED) ? 1 : 0;
}

// true: this lane's transfer is the background fill's and a cover the player waits for is being loaded: it stops reading
// (the connection stays, nothing is thrown away) so the whole link and the card are that cover's; it goes on afterwards
static bool fill_holds(const cover_lane *l)
{
	return __atomic_load_n(&l->on_fill, __ATOMIC_RELAXED) && __atomic_load_n(&covers_core->fg_jobs, __ATOMIC_RELAXED) > 0;
}

typedef struct { long timeout, low_speed; } file_limits;

/* These new strings have separate slots from the sealed cover string pool. */
static const char pack_manifest_url[] COVERS_WORKER_SECTION("pack_manifest_url") =
	APP_DATA_URL "manifest.json";
static const char cover_protocols[] COVERS_WORKER_SECTION("cover_protocols") = "http,https";

static file_limits transfer_limits(const char *url, bool pack, bool filling)
{
	/* At 17 KiB/s on Old 3DS, 4 MiB takes about 241 seconds before connection setup. */
	if (pack && strcmp(url, pack_manifest_url)) return (file_limits){300L, 1024L};
	if (filling) return (file_limits){600L, 1L};
	return (file_limits){30L, 0L};
}

static bool lane_lookup_stop(void *l) { return transfer_progress(l, 0, 0, 0, 0) != 0; }   // as a transfer stops
// One transfer into a file on the SD card, at most limit bytes (caller holds
// the lane's lock). *aborted: HOME, sleep, exit or a game start stopped it.
static CURLcode fetch_file_ex(cover_lane *l, const char *url, const char *path, size_t limit, long *code, bool *aborted, bool *data_full)
{
	__atomic_store_n(&covers_core->transfers[l->index].transfer_bytes, 0, __ATOMIC_RELAXED);
	*code = 0; *aborted = false;
	if (data_full) *data_full = false;
	if (!l->easy) l->easy = curl_easy_init();
	CURL *c = l->easy;
	if (!c || (!l->multi && !(l->multi = curl_multi_init())))
		return CURLE_FAILED_INIT;
	struct curl_slist *addresses = NULL; bb_dns_result found;   // names: bb_dns.h (never curl's or the system's), fail closed
	if (!bb_dns_curl(c, url, NULL, 0, lane_lookup_stop, l, &addresses, &found))
		return (*aborted = found == BB_DNS_STOPPED) ? CURLE_ABORTED_BY_CALLBACK : CURLE_COULDNT_RESOLVE_HOST;
	bool pack = data_full != NULL;
	CURLcode policy = curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, pack ? 0L : 1L);
	if (policy == CURLE_OK) policy = curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, pack ? "https" : cover_protocols);
	if (pack && policy == CURLE_OK) policy = curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
	if (pack && policy == CURLE_OK) policy = curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
	if (policy == CURLE_OK) policy = curl_easy_setopt(c, CURLOPT_CAINFO, "romfs:/certs.pem");
	if (policy != CURLE_OK) return bb_dns_curl_done(c, addresses, policy), policy;
	cover_file_t m = { .file = fopen(path, "wb"), .limit = limit, .easy = c, .lane = l };
	if (!m.file) return bb_dns_curl_done(c, addresses, CURLE_OK), CURLE_WRITE_ERROR;
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &m);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, transfer_progress);
	curl_easy_setopt(c, CURLOPT_XFERINFODATA, l);
	curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
	// a fill transfer may be held for as long as the player's cover takes: a stall (nothing read for 30 s, not counting the
	// hold) ends it, and 10 minutes is the most it may take; every other transfer keeps its 30 s
	bool filling = !pack && __atomic_load_n(&l->on_fill, __ATOMIC_RELAXED);
	file_limits bounds = transfer_limits(url, pack, filling);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, bounds.timeout);
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, bounds.low_speed);
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
	curl_easy_setopt(c, CURLOPT_USERAGENT, "BreadBox/" BB_VERSION);
	// the handle is reused for every cover: one TLS handshake (seconds on
	// the 3DS CPU) instead of one per cover
	curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
	curl_easy_setopt(c, CURLOPT_SHARE, covers_curl_share);
	curl_easy_setopt(c, CURLOPT_DNS_CACHE_TIMEOUT, -1L);   // the addresses bb_dns handed over (it keeps them by TTL)

	CURLcode rc = CURLE_ABORTED_BY_CALLBACK; int running = 1;
	__atomic_store_n(&l->open, true, __ATOMIC_RELEASE);
	unsigned spins = 0; bool held = false;
	__atomic_add_fetch(&covers_attempts, 1, __ATOMIC_RELAXED);
	if (data_full) {
		rc = bb_fetch_run(l->multi, c, lane_lookup_stop, l, NULL);
	} else {
		curl_multi_add_handle(l->multi, c);
		for (;;) {
			if (lane_lookup_stop(l)) {   // the owning thread alone removes and closes the handle
				*aborted = true;
				break;
			}
			bool hold = fill_holds(l);
			if (hold != held) {
				curl_easy_pause(c, hold ? CURLPAUSE_RECV : CURLPAUSE_CONT);
				held = hold;
				if (hold) __atomic_store_n(&l->yielded, true, __ATOMIC_RELAXED);
			}
			if (curl_multi_perform(l->multi, &running) != CURLM_OK || !running)
				break;
			spins++;
			// Never wait inside SOC: a blocking poll monopolizes its shared IPC
			// session, including the developer server and HOME socket calls.
			curl_multi_poll(l->multi, NULL, 0, 0, NULL);
			svcSleepThread(10000000LL);
		}
		CURLMsg *msg; int left;
		while (!*aborted && (msg = curl_multi_info_read(l->multi, &left)))
			if (msg->msg == CURLMSG_DONE)
				rc = msg->data.result;
		curl_multi_remove_handle(l->multi, c);
	}
	// A stop can race a final receive (including a short write from on_data).
	if (covers_paused || covers_quit || (rc == CURLE_ABORTED_BY_CALLBACK && lane_lookup_stop(l))) {
		*aborted = true;
		rc = CURLE_ABORTED_BY_CALLBACK;
	}
	bb_dns_curl_done(c, addresses, rc);
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, code);
	if (pack && rc == CURLE_OK) {
		char *final = NULL;
		if (curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &final) != CURLE_OK || !final || strcmp(final, url))
			rc = CURLE_URL_MALFORMAT;
	}
	{
		double tc = 0, ta = 0, tt = 0, sp = 0;
		curl_easy_getinfo(c, CURLINFO_CONNECT_TIME, &tc);
		curl_easy_getinfo(c, CURLINFO_APPCONNECT_TIME, &ta);
		curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &tt);
/* Preserve the validated release layout; this supported legacy query is diagnostic only. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
		curl_easy_getinfo(c, CURLINFO_SPEED_DOWNLOAD, &sp);
#pragma GCC diagnostic pop
		log_printf("covers: lane %d http %ld %uKB %.2f/%.2f/%.2fs (%.0fKB/s, %u)\n",
			l->index, *code, (unsigned)(m.len / 1024), tc, ta, tt, sp / 1024, spins);
	}
	if (data_full) *data_full = m.full;
	if (fclose(m.file) && rc == CURLE_OK) rc = CURLE_WRITE_ERROR;
	if (*aborted)
		covers_lane_close(l);   // frees the handle of an extra lane: after the last use of it, above
	__atomic_store_n(&covers_last_curl, rc, __ATOMIC_RELAXED);
	__atomic_store_n(&covers_last_http, *code, __ATOMIC_RELAXED);
	if (*aborted) __atomic_add_fetch(&covers_aborted_count, 1, __ATOMIC_RELAXED);
	return rc;
}

static __attribute__((noipa)) CURLcode fetch_file(cover_lane *l, const char *url, const char *path, size_t limit, long *code, bool *aborted)
{
	return fetch_file_ex(l, url, path, limit, code, aborted, NULL);
}

static bool network_error(CURLcode rc)
{
	return rc == CURLE_COULDNT_CONNECT || rc == CURLE_COULDNT_RESOLVE_HOST || rc == CURLE_OPERATION_TIMEDOUT;
}

// no Wi-Fi, no server: every try waits twice as long as the one before (lanes may call it together)
static void net_failed(void)
{
	if (osGetTime() < __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED))
		return;   // already waiting: lanes that were in flight together count as one failure
	u64 back = __atomic_load_n(&covers_net_backoff, __ATOMIC_RELAXED);
	back = back ? back * 2 : 15000;
	if (back > 600000) back = 600000;
	__atomic_store_n(&covers_net_backoff, back, __ATOMIC_RELAXED);
	__atomic_store_n(&covers_net_retry_at, osGetTime() + back, __ATOMIC_RELAXED);
}

// What a request's last failure says: no way to reach any server (no Wi-Fi, no route) is the console's trouble, which
// the shelf says once; a server that is slow, broken or refusing is not.
BB_MENU_CODE static void trouble_note(CURLcode rc)
{
	if (rc == CURLE_COULDNT_RESOLVE_HOST || rc == CURLE_COULDNT_CONNECT)
		covers_offline_note();
}

// ---- sources: the libretro site first, the same pictures on GitHub second (covers_internal.h)
// Session memory per source, used and changed with source_lock held (the lanes share it). A "not found" from a
// source that has never served a picture this session may be a broken server, not a missing cover. asks/hits
// order the sources: the one that has the pictures goes first, so a dead one costs a request only when the
// first has no such file.
#define source_state (covers_core->source)
#define source_lock (covers_core->source_lock)
static const cover_source cover_sources[COVER_SOURCES] BB_MENU_CONST = { { BB_THUMB_ROOT, 0 }, { BB_THUMB_ROOT2, 1 } };
enum { DL_OK, DL_MISS, DL_BAD, DL_ABORT };            // one request
enum { DLV_FOUND, DLV_MISS, DLV_UNPROVEN, DLV_RETRY };   // one picture over all sources

BB_MENU_CODE static void source_url(const cover_source *src, const char *db, const char *esc_name, char *url, size_t cap, bool logo)
{
	char dir[256], tmp[160];
	size_t n = 0;
	for (; db[n] && n < sizeof(tmp) - 1; n++)
		tmp[n] = (src->style && db[n] == ' ') ? '_' : db[n];
	tmp[n] = 0;
	covers_url_escape(tmp, dir, sizeof(dir));
	if (src->style)
		snprintf(url, cap, "%s%s/master/%s/%s.png", src->root, dir, logo ? "Named_Logos" : "Named_Boxarts", esc_name);
	else
		snprintf(url, cap, "%s%s/%s/%s.png", src->root, dir, logo ? "Named_Logos" : "Named_Boxarts", esc_name);
}

BB_MENU_CODE static void state_later(void);

// the answers of earlier starts are kept in the state file ("S <hits> <asks> src<i>")
BB_MENU_CODE static void source_stat_name(int i, char *out, size_t cap) { snprintf(out, cap, "src%d", i); }
#define source_loaded (covers_core->source_loaded)

BB_MENU_CODE static void source_load(void)   // source_lock held
{
	if (source_loaded) return;
	source_loaded = true;
	LightLock_Lock(&covers_state_lock);
	for (int i = 0; i < COVER_SOURCES; i++) {
		char name[12];
		uint32_t hits, asks;
		source_stat_name(i, name, sizeof(name));
		if (boxart_stat_get(name, &hits, &asks) && asks <= 64 && hits <= asks) {
			source_state[i].hits = hits;
			source_state[i].asks = asks;
		}
	}
	LightLock_Unlock(&covers_state_lock);
}

BB_MENU_CODE static void source_store(void)   // before the state file is written
{
	LightLock_Lock(&source_lock);
	LightLock_Lock(&covers_state_lock);
	for (int i = 0; source_loaded && i < COVER_SOURCES; i++) {
		char name[12];
		source_stat_name(i, name, sizeof(name));
		boxart_stat_set(name, source_state[i].hits, source_state[i].asks);
	}
	LightLock_Unlock(&covers_state_lock);
	LightLock_Unlock(&source_lock);
}

BB_MENU_CODE static void source_note(int i, int r)
{
	if (r != DL_BAD && r != DL_ABORT)
		covers_online_note();   // a server answered: the console has a network
	LightLock_Lock(&source_lock);
	source_load();
	source_state_t *st = &source_state[i];
	if (++st->asks > 64) {   // old answers fade, so a source that comes back is trusted again
		st->asks /= 2;
		st->hits /= 2;
	}
	if (!(st->asks & 7))
		state_later();
	if (r == DL_OK) {
		st->up = true;
		st->hits++;
		st->bad_run = 0;
		st->down_until = 0;
		LightLock_Unlock(&source_lock);
		return;
	}
	if (r == DL_BAD)   // a timeout, a 5xx or a broken body: a clean "not found" says nothing about the server
		st->bad_run++;
	if (st->bad_run >= COVER_SOURCE_FAILS) {
		st->bad_run = 0;
		st->down_until = osGetTime() + COVER_SOURCE_DOWN_MS;
		log_printf("covers: source %d down, 10 min\n", i);
	}
	LightLock_Unlock(&source_lock);
}

// The sources to ask for one picture, best first, none that is marked down (all of them if all are).
BB_MENU_CODE static int source_order(int *order)
{
	LightLock_Lock(&source_lock);
	source_load();
	u64 now = osGetTime();
	int n = 0;
	for (int i = 0; i < COVER_SOURCES; i++)
		if (now >= source_state[i].down_until)
			order[n++] = i;
	if (!n)   // all look down: ask them all anyway (the net backoff paces it)
		for (int i = 0; i < COVER_SOURCES; i++)
			order[n++] = i;
	for (int i = 1; i < n; i++) {   // the better hit rate first; ties keep the table order
		for (int j = i; j > 0; j--) {
			const source_state_t *a = &source_state[order[j - 1]], *b = &source_state[order[j]];
			if ((u64)(b->hits + 1) * (a->asks + 2) <= (u64)(a->hits + 1) * (b->asks + 2))
				break;
			int t = order[j];
			order[j] = order[j - 1];
			order[j - 1] = t;
		}
	}
	LightLock_Unlock(&source_lock);
	return n;
}

// true: some source has delivered a picture this session
BB_MENU_CODE static bool source_any_up(void)
{
	LightLock_Lock(&source_lock);
	bool up = false;
	for (int i = 0; i < COVER_SOURCES; i++)
		up |= source_state[i].up;
	LightLock_Unlock(&source_lock);
	return up;
}

// The first connection is set up (a TLS handshake: seconds of the console's CPU) by one lane alone; the other
// background fetches wait until a picture came, and their handshakes then resume that session. A cover the player
// waits for never waits here. The lane that took the gate gives it back when its try is over (first_gate_done).
#define first_owner (covers_core->first_owner)   // the lane index + 1 setting up the first connection, 0 none
BB_MENU_CODE static bool first_gate_open(const cover_lane *self)
{
	if (source_any_up())
		return true;
	int none = 0;
	if (__atomic_compare_exchange_n(&first_owner, &none, self->index + 1, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
		return true;
	return none == self->index + 1;
}
BB_MENU_CODE static void first_gate_done(const cover_lane *self)
{
	int me = self->index + 1;
	__atomic_compare_exchange_n(&first_owner, &me, 0, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

// the file a lane's transfer lands in before it is looked at
BB_MENU_CODE static void lane_tmp(const cover_lane *l, char *out, size_t cap)
{
	if (l->index) snprintf(out, cap, BBP_COVERS_DOWNLOAD_FMT, l->index);
	else snprintf(out, cap, BBP_COVERS_DOWNLOAD_FILE);
}

// One picture from one source (caller holds the lane's lock): at most two symlink hops.
BB_MENU_CODE static int fetch_one(cover_lane *l, const cover_source *src, const char *db, const char *name, u32 **px, int *pw, int *ph, CURLcode *last, spine_logo_pixels *logo)
{
	char cur[256], tmp[64], previous[256];
	snprintf(cur, sizeof(cur), "%s", name);
	lane_tmp(l, tmp, sizeof(tmp));
	for (int hop = 0; hop < 3; hop++) {
		char esc[768], url[1024];
		covers_url_escape(cur, esc, sizeof(esc));
		source_url(src, db, esc, url, sizeof(url), logo != NULL);
		long code;
		bool aborted;
		CURLcode rc = fetch_file(l, url, tmp, 4 * 1024 * 1024, &code, &aborted);
		*last = rc;
		if (aborted || covers_paused || covers_quit) return DL_ABORT;
		if (rc == CURLE_OK && code == 404) return DL_MISS;
		if (rc != CURLE_OK || code != 200) {
			log_printf("covers: %s -> %d / HTTP %ld\n", cur, rc, code);
			return DL_BAD;
		}
		unsigned char sig[8] = { 0 };
		FILE *f = fopen(tmp, "rb");
		size_t got = f ? fread(sig, 1, 8, f) : 0;
		if (f) fclose(f);
		if (got != 8 || memcmp(sig, "\x89PNG\r\n\x1a\n", 8)) {   // not a picture: a link, or an error page
			char next[256];
			if (!covers_link_target(tmp, next, sizeof(next))) {
				log_printf("covers: %s: not a picture\n", cur);
				return DL_BAD;
			}
			if (logo && (!strcmp(next, cur) || (hop && !strcmp(next, previous)))) return DL_BAD;
			strcpy(previous, cur);
			strcpy(cur, next);
			continue;
		}
		u64 td = osGetTime();
		LightLock_Lock(&covers_cpu_lock);
		bool refused = false;
		bool ok = logo ? spine_logo_decode(tmp, logo, &refused) : (*px = decode_png(NULL, 0, tmp, pw, ph)) != NULL;
		LightLock_Unlock(&covers_cpu_lock);
		log_printf("covers: decode %llums%s\n", osGetTime() - td, refused ? " refused" : "");
		// a logo that downloads but cannot be used counts as not found (its marker is written): fetched again it
		// would be refused again (a 1 MB one was fetched 12 times in a session on the Old 3DS)
		return ok ? DL_OK : refused ? DL_MISS : DL_BAD;
	}
	return DL_BAD;
}

typedef struct {
	cover_lane *lane;
	const char *db;
	CURLcode last;
	bool answered;
} spine_fetch;

BB_MENU_CODE static enum spine_logo_answer ask_spine(void *arg, int source, const char *name, spine_logo_pixels *logo)
{
	spine_fetch *f = arg;
	if (covers_quit || covers_paused || __atomic_load_n(&f->lane->abandon, __ATOMIC_RELAXED))
		return SPINE_LOGO_STOP;
	char clean[BOXART_NAME];
	covers_thumb_name(name, clean, sizeof(clean));
	int result = fetch_one(f->lane, &cover_sources[source], f->db, clean, NULL, NULL, NULL, &f->last, logo);
	if (result == DL_OK || result == DL_MISS) f->answered = true;
	if (result == DL_OK) return SPINE_LOGO_FOUND;
	if (result == DL_MISS) return SPINE_LOGO_MISSING;
	return result == DL_ABORT ? SPINE_LOGO_STOP : SPINE_LOGO_RETRY;
}

BB_MENU_CODE enum spine_logo_answer covers_spine_download(cover_lane *lane, const cover_record *r, spine_logo_pixels *out)
{
 COVER_WORKER_REQUIRE_IO(SPINE_LOGO_STOP);
	const bb_system_t *system = r->system;
	const bb_spine_art *spine = system ? system->spine_art : NULL;
	if (!spine || !system->cover_db)
		return SPINE_LOGO_STOP;
	if (osGetTime() < __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED))
		return SPINE_LOGO_RETRY;
	char names[BOXART_MAX_CANDIDATES][BOXART_NAME], db[160];
	int n = 0;
	const char *separator = strchr(system->cover_db, '|');
	size_t len = separator ? (size_t)(separator - system->cover_db) : strlen(system->cover_db);
	if (!len || len >= sizeof(db)) return SPINE_LOGO_STOP;
	memcpy(db, system->cover_db, len);
	db[len] = 0;
	if (system->cover_candidates)
		n = system->cover_candidates(r->path, *r->group ? r->group : NULL, names, BOXART_MAX_CANDIDATES);
	if (!n && spine->library_rows) {
		/* A library row: the names its cover is looked up by (the file's own, else its disc serial's). */
		char own[BOXART_NAME], serial[10] = "";
		boxart_sanitize(r->key, own, sizeof(own));
		if (!boxart_name_known(BOXART_DIR "/names.txt", own) && r->path[0]) boxart_disc_serial(r->path, serial);
		n = boxart_candidates(BOXART_DIR "/names.txt", BOXART_DIR "/serials.idx", r->key, serial, names, BOXART_MAX_CANDIDATES);
	}
	if (!n) {
		/* "gba/Name"; a library row's key is the bare name. */
		const char *slash = strchr(r->key, '/'), *name = slash ? slash + 1 : r->key;
		if (!*name || strlen(name) >= sizeof(names[0])) return SPINE_LOGO_STOP;
		strcpy(names[n++], name);
	}
	spine_fetch fetch = { .lane = lane, .db = db };
	LightLock_Lock(&lane->lock);
	enum spine_logo_answer result = spine_logo_search(names, n, spine->raw_first, ask_spine, &fetch, out);
	char tmp[64];
	lane_tmp(lane, tmp, sizeof(tmp));
	remove(tmp);
	LightLock_Unlock(&lane->lock);
	if (fetch.answered) covers_online_note();
	if (result == SPINE_LOGO_FOUND)
		__atomic_store_n(&covers_net_backoff, 0, __ATOMIC_RELAXED);
	else if (result == SPINE_LOGO_RETRY && !fetch.answered && network_error(fetch.last)) {
		trouble_note(fetch.last);
		net_failed();
	}
	return result;
}
// The picture of one candidate name, from the first source that has it. *retry false: every source
// asked answered "not found" (l->verdict then says whether that may be remembered).
BB_MENU_CODE static u32 *download(cover_lane *l, const char *key, bool *retry, int *pw, int *ph)
{
	char name[256], db[160] = "Sony - PlayStation";
	const char *slash = strchr(key, '/');
	char id[16];
	if (slash && (size_t)(slash - key) < sizeof(id)) {
		snprintf(id, sizeof(id), "%.*s", (int)(slash - key), key);
#ifdef BB_COVER_MULTIDB
		/* "id|N/name": the N-th database of a system that lists several in cover_db (Game Boy builds). */
		unsigned which = 0;
		char *bar = strchr(id, '|');
		if (bar) { which = (unsigned)atoi(bar + 1); *bar = 0; }
		const bb_system_t *system = bb_system_by_id(id);
		if (!system || !covers_database(system->cover_db, which, db, sizeof(db))) { *retry = false; l->verdict = DLV_UNPROVEN; return NULL; }
#else
		const bb_system_t *system = bb_system_by_id(id);
		if (!system || !system->cover_db) { *retry = false; l->verdict = DLV_UNPROVEN; return NULL; }
		snprintf(db, sizeof(db), "%s", system->cover_db);
#endif
		key = slash + 1;
	}
	covers_thumb_name(key, name, sizeof(name));

	int order[COVER_SOURCES];
	int usable = source_order(order);

	u32 *px = NULL;
	int tried = 0, clean = 0;
	bool proven = false, aborted = false;
	CURLcode last = CURLE_OK;
	for (int k = 0; k < usable && !px && !aborted; k++) {
		int i = order[k];
		int r = fetch_one(l, &cover_sources[i], db, name, &px, pw, ph, &last, NULL);
		if (r == DL_ABORT) { aborted = true; break; }
		source_note(i, r);
		tried++;
		if (r == DL_MISS) {
			clean++;
			LightLock_Lock(&source_lock);
			proven |= source_state[i].up;
			LightLock_Unlock(&source_lock);
		}
	}
	{
		char tmp[64];
		lane_tmp(l, tmp, sizeof(tmp));
		remove(tmp);
	}
	if (px) {
		l->verdict = DLV_FOUND;
		*retry = true;
		__atomic_store_n(&covers_net_backoff, 0, __ATOMIC_RELAXED);
		covers_online_note();
		__atomic_add_fetch(&covers_downloaded, 1, __ATOMIC_RELAXED);
		return px;
	}
	if (aborted) {
		l->verdict = DLV_RETRY;
		*retry = true;
		return NULL;
	}
	__atomic_add_fetch(&covers_failures, 1, __ATOMIC_RELAXED);
	if (tried && clean == tried) {   // every source asked said "not found"
		// Worth remembering only when no source was left out (one that was skipped may have the picture) and one of
		// them has delivered pictures this session (a server that says 404 to everything proves nothing).
		l->verdict = (tried == COVER_SOURCES && proven) ? DLV_MISS : DLV_UNPROVEN;
		*retry = false;
		return NULL;
	}
	l->verdict = DLV_RETRY;
	*retry = true;
	if (!clean) {   // nothing but trouble: not again at once
		trouble_note(last);
		net_failed();
		log_printf("covers: no source, retry in %llus\n", __atomic_load_n(&covers_net_backoff, __ATOMIC_RELAXED) / 1000);
	}
	return NULL;
}

// Select one requested logo while holding the list lock. The caller claims it before unlocking. card_only: from the
// card only (no download); only: that system's logo only (NULL: any).
static BB_MENU_CODE int logo_pick(bool card_only, const bb_system_t *only)
{
	bool online = !card_only && !sw_nonet && !__atomic_load_n(&covers_core->fg_jobs, __ATOMIC_RELAXED) &&
	              osGetTime() >= __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED);
	for (unsigned i = 0; i < bb_system_count && i < BB_MAX_SYSTEMS; i++) {
		const covers_logo_state *logo = &covers_logos[i];
		if (only && bb_systems[i] != only) continue;
		if (logo->wanted && !logo->px && !logo->loading &&
		    (!logo->checked || logo->have || (online && !logo->tried)))
			return (int)i;
	}
	return -1;
}
static BB_MENU_CODE u32 *logo_download(cover_lane *lane, const bb_system_t *system, const char *path, int *w, int *h, bool *tried)
{
	char tmp[128];
	mkdir(LOGO_DIR, 0777);
	logo_path(system, ".tmp", tmp, sizeof(tmp));
	long code;
	bool aborted;
	LightLock_Lock(&lane->lock);
	CURLcode rc = fetch_file(lane, system->logo_url, tmp, 256 * 1024, &code, &aborted);
	if (!aborted && rc != CURLE_OK && network_error(rc)) net_failed();
	LightLock_Unlock(&lane->lock);

	u32 *px = !aborted && rc == CURLE_OK && code == 200 ?
	          covers_mark_decode(tmp, LOGO_MAX, w, h) : NULL;
	px = covers_publish_downloaded_logo(px, path, tmp);
	*tried = !px && !aborted && !network_error(rc);
	log_printf("covers: logo %s -> %s (curl %d, HTTP %ld)\n", system->id, px ? "saved" : "none", rc, code);
	return px;
}

static BB_MENU_CODE void logo_work(cover_lane *lane, int i, bool cached)
{
	const bb_system_t *system = bb_systems[i];
	char path[128];
	int w = 0, h = 0;
	bool tried = false;
	logo_path(system, ".png", path, sizeof(path));
	u32 *px = cached ? covers_load_cached_logo(system, path, sizeof path, &w, &h) :
	                   logo_download(lane, system, path, &w, &h, &tried);

	covers_lock();
	covers_logo_state *logo = &covers_logos[i];
	logo->checked = true;
	logo->loading = false;
	logo->have = px != NULL;
	logo->tried = tried;
	logo->px = px;
	logo->w = w;
	logo->h = h;
	LightLock_Unlock(&covers_list_lock);
}

// Data pack updates (datapack.c) use the same connection, lock and pauses.
#ifdef BB_DATAPACK_FIXTURE
static bool datapack_network_enabled(void) { return !sw_nonet || datapack_fixture_enabled(); }
#else
#define datapack_network_enabled() (!sw_nonet)
#endif
static bool datapack_stop(void) { return covers_quit || covers_paused; }
static int datapack_fetch(const char *url, const char *path, size_t limit, long *http)
{
#ifdef BB_DATAPACK_FIXTURE
	int fixture = datapack_fixture_fetch(url, path, limit, http, datapack_stop);
	if (fixture >= 0) return fixture;
	if (sw_nonet) return DP_FETCH_ABORT;
#endif
	bool aborted, full;
	CURLcode rc = fetch_file_ex(&covers_lanes[0], url, path, limit, http, &aborted, &full);
	if (aborted) return DP_FETCH_ABORT;
	if (full) return DP_FETCH_LIMIT;
	if (network_error(rc) || rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_RECV_ERROR) {
		net_failed();
		return DP_FETCH_NET;
	}
	return rc == CURLE_OK ? DP_FETCH_OK : DP_FETCH_FAIL;
}

// ---------------------------------------------------------------- worker

#define flush_due (covers_core->flush_due)   // the state file is written then (0: nothing waits)
// The state file is a whole-file replace (about six SD operations of 50-600 ms each on a console, and every other file write waits
// behind them: a Settings screen froze for up to 1.8 s on the owner's New in the middle of a fill). So it is written when the
// lanes have nothing left to do, at exit, and otherwise at most once in
// COVER_STATE_FLUSH_MS of a long fill. What a power cut loses is the last few entries (a miss to ask again, a source's tally):
// never a wrong cover, the file itself is replaced atomically (safefile).
#ifndef COVER_STATE_FLUSH_MS
#define COVER_STATE_FLUSH_MS 180000
#endif
BB_MENU_CODE static void state_later(void)
{
	if (!__atomic_load_n(&flush_due, __ATOMIC_RELAXED))
		__atomic_store_n(&flush_due, osGetTime() + COVER_STATE_FLUSH_MS, __ATOMIC_RELAXED);
}

void covers_state_flush(void)
{
 COVER_WORKER_REQUIRE_IO();
	__atomic_store_n(&flush_due, 0, __ATOMIC_RELAXED);
	source_store();
	LightLock_Lock(&covers_state_lock);
	boxart_misses_save(COVER_STATE, BB_VERSION COVER_STATE_SUFFIX);
	LightLock_Unlock(&covers_state_lock);
}
// A cover that has to come from the network (nothing cached): a finished
// cover, or false. *retry false: the database has no such picture. A picture
// it did not have lately is not asked for again (boxart_miss_*).
static bool fetch_cover(cover_lane *l, const game_t *g, bool *retry, cover_t *c)
{
	if (covers_quit || sw_nonet)
		return false;
	LightLock_Lock(&covers_state_lock);
	bool missed = boxart_miss_known(g->cover_key, osGetTime());
	LightLock_Unlock(&covers_state_lock);
	if (missed) {
		__atomic_add_fetch(&covers_miss_skips, 1, __ATOMIC_RELAXED);
		*retry = false;
		return false;
	}
	// the picture named like the file, else the disc's serial, else the same title
	char own[BOXART_NAME], serial[10] = "", cand[BOXART_MAX_CANDIDATES][BOXART_NAME], disc[PATH_LEN];
	boxart_sanitize(g->cover_key, own, sizeof(own));
	// a rescan can free g while we read the disc: keep our own copy of its path
	snprintf(disc, sizeof(disc), "%s", g->ndiscs > 0 ? g->discs[0] : "");  
	if (!strchr(g->cover_key, '/') && !boxart_name_known(BOXART_DIR "/names.txt", own) && disc[0])
		boxart_disc_serial(disc, serial);
	int n;
 const char *slash=strchr(g->cover_key,'/');char id[16]={0};
 if(slash && (size_t)(slash-g->cover_key)<sizeof(id))snprintf(id,sizeof(id),"%.*s",(int)(slash-g->cover_key),g->cover_key);
 const bb_system_t *system=id[0]?bb_system_by_id(id):NULL;
 if(system && system->cover_candidates) {
  n=system->cover_candidates(disc,g->group,cand,BOXART_MAX_CANDIDATES);
#ifdef BB_COVER_MULTIDB
  int db=covers_database_for_path(system->cover_db,system->extensions,disc);
#endif
  for(int i=0;i<n;i++) {
   char tmp[BOXART_NAME];
#ifdef BB_COVER_MULTIDB
   if(db>0)snprintf(tmp,sizeof(tmp),multidb_candidate,id,db,cand[i]);
   else
#endif
   snprintf(tmp,sizeof(tmp),"%s/%.230s",id,cand[i]);
   strcpy(cand[i],tmp);
  }
 } else if(system) {
#ifdef BB_COVER_MULTIDB
  n=multidb_candidates(cand,id,slash+1,system->cover_db);
#else
  n=1;snprintf(cand[0],sizeof(cand[0]),"%s/%.230s",id,slash+1);
#endif
 } else
 n = boxart_candidates(BOXART_DIR "/names.txt", BOXART_DIR "/serials.idx", g->cover_key, serial,
	                          cand, BOXART_MAX_CANDIDATES);
	bool ok = false, all_404 = n > 0, remember = true;
	LightLock_Lock(&l->lock);
	for (int i = 0; i < n && all_404 && !ok; i++) {
		if (covers_quit || covers_paused || osGetTime() < __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED)) {
			all_404 = false;
			break;
		}
		int w = 0, h = 0;
		bool r = true;
		u32 *px = download(l, cand[i], &r, &w, &h);
		if (px) LightLock_Lock(&covers_cpu_lock);
		ok = px && pack_cover(px, w, h, c);
		if (px) LightLock_Unlock(&covers_cpu_lock);
		free(px);
		if (ok && strcmp(cand[i], own))
			__atomic_add_fetch(&covers_other_names, 1, __ATOMIC_RELAXED);
		if (ok || r)
			all_404 = false;   // got it, or no word from the database: not "it has none"
		else if (l->verdict != DLV_MISS)
			remember = false;   // "not found" from a server that may be broken: this session only
	}
	LightLock_Unlock(&l->lock);
	if (!ok && all_404) {
		*retry = false;
		// Only a "not found" that every source gave, one of them proven, is kept for 14 days. Any other (a source
		// left out, a server that says it to everything) is this session's: asked again next start.
		if (remember) {
			LightLock_Lock(&covers_state_lock);
			boxart_miss_add(g->cover_key, osGetTime());
			LightLock_Unlock(&covers_state_lock);
			state_later();   // written when the worker is idle: a library full of misses is one write, not one each
		}
		log_printf(remember ? "covers: %s: none (%d names): again in 14 days\n"
		                    : "covers: %s: none, unsure (%d names): next session\n", g->cover_key, n);
	}
	return ok;
}

// The cover cache holds the picture for this game's file name; a PNG of the
// player's own beats it. Marks the cache with the PNG's size and time, so a
// changed PNG is picked up and a removed one gives the game back to the download.
static inline __attribute__((always_inline)) bool load_user_cover(const char *key, const char *own, const char *path, cover_t *c, bool *fresh)
{
	struct stat ps, cs;
	long size = 0, mtime = 0;
	bool png = (strchr(key, '/') || own_png_maybe(key)) && !stat(own, &ps) && S_ISREG(ps.st_mode);
	LightLock_Lock(&covers_state_lock);   // the table is changed by every lane that finishes a cover
	bool marked = boxart_user_get(key, &size, &mtime);
	LightLock_Unlock(&covers_state_lock);
	if (!png) {
		if (marked) {   // the PNG is gone: the cover made from it goes too
			remove(path);
			LightLock_Lock(&covers_state_lock);
			boxart_user_clear(key);
			LightLock_Unlock(&covers_state_lock);
			state_later();
		}
		return false;
	}
	if (marked && size == (long)ps.st_size && mtime == (long)ps.st_mtime && !stat(path, &cs) && read_cv2(path, c)) {
		__atomic_add_fetch(&covers_cache_hits, 1, __ATOMIC_RELAXED);
		return true;
	}
	int w, h;
	u32 *px = decode_png(NULL, 0, own, &w, &h);
	if (!px) {
		log_printf("covers: %s: own picture unreadable\n", own);
		return false;
	}
	bool ok = pack_cover(px, w, h, c);
	free(px);
	if (ok) {
		*fresh = true;
		write_cv2(path, c);
		LightLock_Lock(&covers_state_lock);
		boxart_user_set(key, (long)ps.st_size, (long)ps.st_mtime);
		LightLock_Unlock(&covers_state_lock);
		state_later();
	}
	return ok;
}

// *fresh: the cover is new (not the cached one): its small copy is made again
__attribute__((noinline, optimize("Oz"))) bool covers_worker_load_cover(cover_lane *l, const game_t *g, bool *retry, bool refresh, bool cache_only, cover_t *c, bool *fresh)
{
	char path[PATH_LEN], legacy[PATH_LEN], own[PATH_LEN];
	covers_cache_path(g->cover_key, ".cv2", path, sizeof(path));
	covers_legacy_path(g->cover_key, ".png", own, sizeof(own));

 if (strchr(g->cover_key,'/') && g->ndiscs) {
  // Beside the ROM, then its covers/ folder, then the shared covers/gba folder.
  char local[PATH_LEN], stem[256];
  snprintf(local,sizeof(local),"%s",g->discs[0]);
  char *base=strrchr(local,'/'); base=base?base+1:local;
  snprintf(stem,sizeof(stem),"%.255s",base); char *dot=strrchr(stem,'.'); if(dot)*dot=0;
  char *ext=strrchr(base,'.'); if(ext)*ext=0;
  size_t end=strlen(local); snprintf(local+end,sizeof(local)-end,".png");
  struct stat st;
  if (stat(local,&st)) { *base=0; size_t dir=strlen(local); snprintf(local+dir,sizeof(local)-dir,"covers/%s.png",stem); }
  if (!stat(local,&st)) snprintf(own,sizeof(own),"%s",local);
 }
 // 1. the player's own PNG, then our cache (a finished texture)
	if (!refresh && load_user_cover(g->cover_key, own, path, c, fresh))
		return true;
	if (!refresh && read_cv2_or_legacy(g->cover_key, path, c)) {
		__atomic_add_fetch(&covers_cache_hits, 1, __ATOMIC_RELAXED);
		return true;
	}
	// 2. the old small cache: show it now, the full size one comes later
	covers_legacy_path(g->cover_key, ".bin", legacy, sizeof(legacy));
	if (!refresh && read_legacy(legacy, c)) {
		c->lowres = !sw_nonet;
		__atomic_add_fetch(&covers_cache_hits, 1, __ATOMIC_RELAXED);
		return true;
	}
	// 3. download (not for a neighbour of the selection: it only takes what is on the card)
	if (cache_only) {
		*retry = false;
		return false;
	}
	if (!fetch_cover(l, g, retry, c))
		return false;
	*fresh = true;
	write_cv2(path, c);
	LightLock_Lock(&covers_state_lock);
	boxart_user_clear(g->cover_key);
	boxart_miss_remove(g->cover_key);   // it exists after all: whatever said "none" before was wrong
	LightLock_Unlock(&covers_state_lock);
	state_later();   // written when the worker is idle, not once per cover
	return true;
}

// Replace an old small cover with the full size one. A picture the database
// does not have (404) makes the small one final.
static bool upgrade_cover(cover_lane *l, const game_t *g, bool *retry, cover_t *c, bool from_legacy)
{
	char path[PATH_LEN], legacy[PATH_LEN];
	covers_cache_path(g->cover_key, ".cv2", path, sizeof(path));
	covers_legacy_path(g->cover_key, ".bin", legacy, sizeof(legacy));
	*retry = true;
	bool ok = fetch_cover(l, g, retry, c);
	if (from_legacy && !ok && !*retry)
		ok = read_legacy(legacy, c);
	if (ok) {
		write_cv2(path, c);
		__atomic_add_fetch(&covers_upgraded, 1, __ATOMIC_RELAXED);
	}
	return ok;
}


// Nothing to load for the screen: make small copies of cached covers that
// have none yet (nearest to the selection first), and save the small cover
// file a few seconds after the last change. true: did something.
static bool thumbs_idle_work(void)
{
	if (!covers_thumbs_loaded || covers_quit || covers_paused)
		return false;
	int n, game = -1;
	bool save = false;
	covers_lock();
	// Claim before even reading the library count: stop_wait must cover every
	// worker access to the list, including idle thumbnail selection.
	if (!covers_job_allowed(JOB_SMALL_IDLE)) {   // (asked again under the lock: a return may have begun since)
		LightLock_Unlock(&covers_list_lock);
		return false;
	}
	n = library_count();
	if (covers_thumb_tried_n != n) {
		free(covers_thumb_tried);
		covers_thumb_tried = calloc(n ? n : 1, 1);
		covers_thumb_tried_n = covers_thumb_tried ? n : 0;
	}
	for (int d = 0; covers_thumb_tried && d < n && game < 0; d++)
		for (int side = 0; side < 2 && game < 0; side++) {
			int i = (covers_focus_game < 0 ? 0 : covers_focus_game) + (side ? -d : d);
			if (i < 0 || i >= n || covers_thumb_tried[i])
				continue;
			covers_thumb_tried[i] = 1;
			const game_t *g = library_get(i);
			if (g && covers_thumb_find(covers_name_hash(g->cover_key)) < 0)
				game = i;
		}
	cover_record scratch;
	const game_t *g = game >= 0 ? cover_game(game, &scratch) : NULL;
	// the whole file is rewritten: not while lanes are bringing covers (once per batch, when they are done)
	bool lanes_busy = false;
	for (int i = 0; i < COVER_LANES; i++)
		lanes_busy |= covers_core->inflight[i] != 0;
	if (game < 0 && covers_thumbs_dirty && !lanes_busy && osGetTime() - covers_thumbs_dirty_at > 3000)
		save = true;
	if (game >= 0 || save)
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
	LightLock_Unlock(&covers_list_lock);
	if (save)
		thumbs_save();
	else if (game >= 0) {
		char path[PATH_LEN];
		cover_t c = { 0 };
		if (g) {
			covers_cache_path(g->cover_key, ".cv2", path, sizeof(path));
			bool ok = read_cv2_or_legacy(g->cover_key, path, &c);
			if (!ok) {
				covers_legacy_path(g->cover_key, ".bin", path, sizeof(path));
				ok = read_legacy(path, &c);
			}
			if (ok) {
				thumb_make(g->cover_key, &c, false);
				__atomic_add_fetch(&covers_thumb_filled, 1, __ATOMIC_RELAXED);
			}
			covers_buf_free(c.data);
		}
		// leave the UI core some room on Old 3DS (the worker shares core 0 there)
		svcSleepThread(g_new3ds ? 1000000LL : 8000000LL);
	}
	if (game >= 0 || save)
		__atomic_sub_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
	return game >= 0 || save;
}

// The cover slot the player waits on most (the UI ranks them: the selection first, then outward), or an old small
// cover to swap for the full size one when nothing waits. -1 none. Caller holds covers_list_lock.
BB_MENU_CODE static int pick_slot(int *game, bool *upgrade, u64 *key)
{
	int pick = -1, best = 1 << 30;
	u64 h;
	*upgrade = false;
	*key = 0;
	for (int i = 0; i < SLOTS; i++) {
		if (covers_slots[i].state != 1 || osGetTime() < covers_slots[i].retry_at)
			continue;
		// not asked for in the last few frames: scrolled away
		if (covers_slot_stale(&covers_slots[i])) {
			covers_slots[i].state = 0;
			covers_slots[i].game = -1;
			continue;
		}
		bool known = covers_key_hash(covers_slots[i].game, &h);
		if (known && covers_inflight_has(h))   // a lane is on this cover (the fill, or another slot of the same key)
			continue;
		int d = (int)covers_slots[i].rank;
		if (d < best) {
			best = d;
			pick = i;
			*game = covers_slots[i].game;
			*key = known ? h : 0;
		}
	}
	if (pick >= 0 || covers_quit || covers_paused)
		return pick;
	for (int i = 0; i < SLOTS; i++) {   // nothing new to load: swap a shown old small cover
		if (!covers_upgrade_due(&covers_slots[i])) continue;
		bool known = covers_key_hash(covers_slots[i].game, &h);
		if (known && covers_inflight_has(h))
			continue;
		if ((int)covers_slots[i].rank < best) {
			best = covers_slots[i].rank;
			pick = i;
			*game = covers_slots[i].game;
			*upgrade = true;
			*key = known ? h : 0;
		}
	}
	return pick;
}

// A lane with nothing to fetch. Lane 0 makes small copies (claiming its own busy count). The others, once quiet for a
// while, give their connection back (the heap is small; a lane that closes at once pays a new handshake for the next
// cover). true: it did something, look again.
BB_MENU_CODE static bool lane_idle(cover_lane *lane)
{
	if (lane->index == 0)
		return covers_job_allowed(JOB_SMALL_IDLE) && thumbs_idle_work();
	u64 now = osGetTime();
	if (!lane->idle_since)
		lane->idle_since = now;
	else if (now - lane->idle_since > COVER_LANE_IDLE_MS && covers_lane_is_open(lane) && covers_job_allowed(JOB_LANE_CLOSE)) {
		LightLock_Lock(&lane->lock);
		covers_lock();
		bool close = covers_job_allowed(JOB_LANE_CLOSE) && covers_lane_is_open(lane);
		if (close) covers_busy_workers++;
		LightLock_Unlock(&covers_list_lock);
		if (close) covers_lane_close(lane);
		LightLock_Unlock(&lane->lock);
		if (close) covers_busy_workers--;
	}
	return false;
}

// A slot's job ended (caller holds the list lock): the picture goes to the slot, or the reason it has none.
BB_MENU_CODE static void slot_done(const lane_work *work, int lane, bool ok, bool retry, cover_t *c)
{
	int pick = work->pick;
	bool upgrade = work->upgrade;
	const char *key = work->item ? work->item->cover_key : NULL;
	slot_t *s = cover_slot(pick);
	if (covers_core->slot_lane[pick] != lane || !(upgrade ? s->upgrading : s->state == 5))
		return;   // the slot has been reused by another lane
	cover_record current;
	const game_t *now = cover_game(s->game, &current);
	bool spine = pick >= SLOTS;
	if (!now || !key || strcmp(now->cover_key, key) ||
	    (spine && (strcmp(current.path, work->record.path) || strcmp(current.group, work->record.group) ||
	               !covers_spine_matches(cover_spine_slot(pick), &current)))) {
		s->upgrading = false;
		s->shown = false;
		s->state = 0;
		s->game = -1;
		if (spine) free(s->pixels);
		else covers_buf_free(s->pixels);
		s->pixels = NULL;
		return;
	}
	if (spine && !ok && work->cache_only) {
		// A local miss can use the network queue immediately. A lifecycle stop
		// keeps the local probe pending for the next active frame.
		s->cache_only = covers_paused;
		s->state = retry ? 1 : 4;
		s->retry_at = 0;
		return;
	}
	if (!ok && work->cache_only) {
		// The player may have selected this box while its cache-only read was in flight.
		s->state = s->cache_only ? 4 : 1;
		s->retry_at = s->cache_only ? osGetTime() + 10000 : 0;
		return;
	}
	if (ok) {
		if (spine) free(s->pixels);
		else covers_buf_free(s->pixels);
		s->pixels = c->data;
		s->w = c->w;
		s->h = c->h;
		s->lowres = c->lowres;
		if (spine && c->lowres) s->cache_only = false;
		s->brightness = c->brightness;
		s->publisher = c->publisher;
		s->refresh = false;
		c->data = NULL;
	}
	covers_finish_slot_work(s, lane, spine, ok, retry, c, upgrade);
}

BB_MENU_CODE static void claim_slot(cover_lane *lane, lane_work *w)
{
	bool spine = w->pick >= SLOTS;
	slot_t *slot = cover_slot(w->pick);
	w->item = cover_game(w->game, &w->record);
	u64 key = w->item ? covers_name_hash(w->item->cover_key) : 0;
	if (spine && (!w->item || !covers_spine_matches(cover_spine_slot(w->pick), &w->record))) {
		slot->state = 0;
		slot->game = -1;
		w->pick = -1;
		w->more = true;
		return;
	}
	if (!spine && key != w->key) {
		// The index can publish between lookup and claim. Try again before assigning a dedup key.
		w->pick = -1;
		w->more = true;
		return;
	}
	covers_core->slot_lane[w->pick] = (signed char)lane->index;
	__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
	w->refresh = slot->refresh;
	w->cache_only = slot->cache_only;
	if (w->upgrade)
		slot->upgrading = true;   // stays shown meanwhile
	else
		slot->state = 5;
	if (spine && !w->cache_only)
		__atomic_store_n(&lane->on_fill, true, __ATOMIC_RELAXED);
	else if (!spine && !w->upgrade)
		__atomic_add_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST);
	covers_core->inflight[lane->index] = w->key;
}

// A visible spine's colour asked for while its return waits (main thread asks, a lane reads it). List lock held.
static BB_MENU_CODE int color_pick(void)
{
	for (int i = 0; i < COLOR_WANTS; i++)
		if (covers_core->color_want[i].state == 1) return i;
	return -1;
}

/* The one place a lane picks its next job, in the order above (background interleaved where it always was: the
 * shelf file write and the small covers before the covers, a player's cover first on a single lane). Claims it
 * (counted busy) under the list lock; JOB_NONE with w->more: look again at once. */
BB_MENU_CODE static cover_job lane_claim(cover_lane *lane, lane_work *w)
{
	w->pick = w->game = w->filled = w->logo = w->color = -1;
	w->upgrade = w->refresh = w->cache_only = w->cached_logo = w->flush = w->more = false;
	w->key = 0;
	w->item = NULL;
	if (covers_quit || covers_paused)
		return JOB_NONE;
	__atomic_store_n(&lane->abandon, false, __ATOMIC_RELAXED);
	__atomic_store_n(&lane->on_fill, false, __ATOMIC_RELAXED);
	__atomic_store_n(&lane->yielded, false, __ATOMIC_RELAXED);
	const bool main_lane = lane->index == 0;
	const bool priming = __atomic_load_n(&covers_core->priming, __ATOMIC_ACQUIRE);
	const bb_system_t *only = priming ? covers_core->priming_sys : NULL;   // the returning shelf's system only
	// a waiting return: its file at once; the rest once its first bake pass has asked for everything it needs
	const bool offered = !priming || __atomic_load_n(&covers_core->offers_ready, __ATOMIC_ACQUIRE);
	cover_job job = JOB_NONE;
	if (main_lane && spine_pack_wants_read() && covers_job_allowed(JOB_SHELF_READ))
		job = JOB_SHELF_READ;
	else if (main_lane && offered && covers_job_allowed(JOB_MARK_CARD) && (w->logo = logo_pick(true, only)) >= 0)
		job = JOB_MARK_CARD;
	else if (main_lane && spine_pack_wants_write() && covers_job_allowed(JOB_SHELF_WRITE))
		job = JOB_SHELF_WRITE;
	else if (main_lane && (!covers_thumbs_loaded || !covers_own_pngs_ok) && covers_job_allowed(JOB_SMALL_COVERS))
		job = JOB_SMALL_COVERS;
	if (job != JOB_NONE) {
		if (job == JOB_MARK_CARD) {
			covers_logos[w->logo].loading = true;
			w->cached_logo = true;
		}
		if (job == JOB_SMALL_COVERS) covers_thumbs_loading = true;
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		return job;
	}
	if (covers_lane_count == 1 && covers_job_allowed(JOB_COVER) && (w->pick = pick_slot(&w->game, &w->upgrade, &w->key)) >= 0)
		job = JOB_COVER;
	else if (offered && covers_job_allowed(JOB_SPINE_CARD) && (w->pick = covers_spine_pick(&w->game, &w->upgrade, true, false)) >= 0)
		job = JOB_SPINE_CARD;
	else if (covers_lane_count > 1 && covers_job_allowed(JOB_COVER) && (w->pick = pick_slot(&w->game, &w->upgrade, &w->key)) >= 0)
		job = JOB_COVER;
	if (job != JOB_NONE) {
		claim_slot(lane, w);
		return w->pick >= 0 ? job : JOB_NONE;   // (a moved slot: w->more, look again)
	}
	// the returning shelf's file first: its colours and logos may make these unnecessary
	const bool pack_busy = covers_core->pack_want || covers_core->pack_need || covers_core->pack_read;
	if (offered && !pack_busy && covers_job_allowed(JOB_COLOR_ONE) && (w->color = color_pick()) >= 0) {
		covers_core->color_want[w->color].state = 2;
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		return JOB_COLOR_ONE;
	}
	// migrate legacy covers and spine logos before scanning or downloading spines
	if (main_lane && storage_migrate_due() && covers_job_allowed(JOB_STORAGE_MIGRATE)) {
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		return JOB_STORAGE_MIGRATE;
	}
	// which spines have a logo file: after the reads of those known to (a read does not need it; a spine whose logo
	// is absent waits for it)
	if (main_lane && offered && !pack_busy && !spine_cards_listed() && covers_job_allowed(JOB_CARD_LIST)) {
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		return JOB_CARD_LIST;
	}
	u64 due = __atomic_load_n(&flush_due, __ATOMIC_ACQUIRE);
	if (main_lane && covers_job_allowed(JOB_MARK_NET) && (w->logo = logo_pick(false, NULL)) >= 0) {
		covers_logo_state *logo = &covers_logos[w->logo];
		w->cached_logo = !logo->checked || logo->have;
		logo->loading = true;
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		return JOB_MARK_NET;
	}
	if (main_lane && covers_job_allowed(JOB_STATE_FLUSH) && due && osGetTime() >= due) {
		w->flush = true;
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		return JOB_STATE_FLUSH;
	}
	if (!storage_migrate_due() && covers_job_allowed(JOB_SPINE_NET) &&
	    (w->pick = covers_spine_pick(&w->game, &w->upgrade, false, true)) >= 0) {
		claim_slot(lane, w);
		return w->pick >= 0 ? JOB_SPINE_NET : JOB_NONE;
	}
	if (covers_job_allowed(JOB_FILL)) {
		w->filled = covers_fill_pick(lane->index, &w->record);
		w->more = w->filled == -2;
		if (w->filled >= 0) {
			w->item = &w->record.game;
			__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
			__atomic_store_n(&lane->on_fill, true, __ATOMIC_RELAXED);   // its transfer gives way to a cover the player waits for
			return JOB_FILL;
		}
		w->filled = -1;
	}
	if (!w->more && !storage_migrate_due() && covers_job_allowed(JOB_SPINE_NET) &&
	    (w->pick = covers_spine_pick(&w->game, &w->upgrade, false, false)) >= 0) {
		claim_slot(lane, w);
		return w->pick >= 0 ? JOB_SPINE_NET : JOB_NONE;
	}
	// nothing left to start and no lane is on a cover: the batch is over, the state file is written now (once)
	if (main_lane && due && !w->more && covers_job_allowed(JOB_STATE_FLUSH) && !__atomic_load_n(&covers_busy_workers, __ATOMIC_SEQ_CST)) {
		w->flush = true;
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		return JOB_STATE_FLUSH;
	}
	// nothing to fetch for the library: the daily data pack check
	// (not during the network's backoff: the job would skip at once and the lane claim it again, round and round,
	// starving the menu thread of the list lock for the whole backoff)
	if (main_lane && !w->more && covers_job_allowed(JOB_DATA_PACK) && !covers_datapack_claimed && datapack_network_enabled() &&
	    osGetTime() >= __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED) && datapack_due()) {
		covers_datapack_claimed = true;
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		return JOB_DATA_PACK;
	}
	return JOB_NONE;
}

#ifdef BB_NES_STUDIO
BB_MENU_CODE
u32 *covers_recipe_download(cover_lane *lane, const cover_record *item, int *w, int *h)
{
 COVER_WORKER_REQUIRE_IO(NULL);
	char name[BOXART_NAME], tmp[64];
	covers_thumb_name(item->key + 4, name, sizeof(name));
	int order[COVER_SOURCES], n = source_order(order);
	u32 *px = NULL;
	CURLcode last;
	LightLock_Lock(&lane->lock);
	for (int i = 0; i < n && !px && !covers_paused && !covers_quit; i++) {
		int rc = fetch_one(lane, &cover_sources[order[i]], item->system->cover_db, name, &px, w, h, &last, NULL);
		if (rc == DL_ABORT) break;
	}
	lane_tmp(lane, tmp, sizeof(tmp));
	remove(tmp);
	LightLock_Unlock(&lane->lock);
	return px;
}
#endif
#ifdef BB_NES_STUDIO
#define LOAD_SPINE covers_studio_spine_load
#else
#define LOAD_SPINE covers_spine_load
#endif
static __attribute__((noinline)) COVERS_WORKER_SECTION("cover_result")
bool cover_result(cover_lane *lane, const lane_work *w, bool *retry, cover_t *c)
{
	bool spine = w->pick >= SLOTS;
	bool generated = false, fresh = false, repaint = false;
	if (w->upgrade && !spine) {
		covers_lock();
		const slot_t *slot = cover_slot(w->pick);
		generated = slot->game == w->game && slot->publisher == BOX_COVER_GENERATED;
		repaint = generated && covers_strap_stale(slot->brightness);
		LightLock_Unlock(&covers_list_lock);
	}
	if (repaint) {
		bool ok = w->item && covers_repaint_front(w->pick, &w->record, c);
		c->publisher = BOX_COVER_REPAINT;
		return ok;
	}
	if (generated && osGetTime() < __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED)) return false;
	bool ok = w->item && !covers_quit && !covers_paused &&
	          (spine ? LOAD_SPINE(lane, &w->record, w->cache_only, retry, c) : w->upgrade ? upgrade_cover(lane, w->item, retry, c, !generated) : covers_worker_load_cover(lane, w->item, retry, w->refresh, w->cache_only, c, &fresh));
	if (w->filled >= 0)
		first_gate_done(lane);
	if (ok && !spine) covers_offer_strap(&w->record, c);
	if (ok && !spine && covers_thumbs_loaded)
		thumb_make(w->item->cover_key, c, fresh || w->upgrade);
	if (!ok && w->item && w->pick >= 0 && !spine && !w->upgrade && !w->cache_only)
		ok = covers_generated_front(&w->record, *retry, c);
	return ok;
}

// A cover, a spine logo or a fill: load it and hand the result over (claimed by lane_claim).
static void lane_record_result(cover_lane *lane,const lane_work *w,bool ok,bool retry,cover_t *c)
 __attribute__((noipa)) COVERS_WORKER_SECTION("setup_record_cover_result");
static BB_MENU_CODE void lane_load(cover_lane *lane, const lane_work *claimed)
{
	lane_work w = *claimed;
	lane->idle_since = 0;
	int game = w.filled >= 0 ? w.filled : w.game;
	const game_t *g = w.item;
	u64 t0 = osGetTime();
	HT("covers job enter");
	log_printf("covers: start #%d\n", game);
	if (w.filled >= 0)
		for (u64 end = osGetTime() + 30000; !first_gate_open(lane) && !covers_quit && !covers_paused && osGetTime() < end;)
			svcSleepThread(20000000LL);
	bool retry = true;
	lane->confirmed_miss = false;
	cover_t c = { 0 };
	// (a stop that came while it waited for the gate: nothing is started)
	bool spine = w.pick >= SLOTS;
	bool ok = cover_result(lane, &w, &retry, &c);
	log_printf("covers: #%d %s -> %s%s in %llums [%s%s]\n", game, g ? g->cover_key : "?",
		ok ? "ok" : "none", ok && c.lowres ? " (small)" : "", osGetTime() - t0,
		spine ? (w.cache_only ? "spine cache" : "spine") : w.filled >= 0 ? "fill" : w.upgrade ? "upgrade" : "player",
		__atomic_load_n(&lane->yielded, __ATOMIC_RELAXED) ? ", held for the player" : __atomic_load_n(&lane->abandon, __ATOMIC_RELAXED) ? ", scrolled past" : "");
	lane_record_result(lane, &w, ok, retry, &c);
	if (w.pick >= 0 && !spine && !w.upgrade)
		__atomic_sub_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST);
	__atomic_store_n(&lane->on_fill, false, __ATOMIC_RELAXED);
	covers_core->inflight[lane->index] = 0;
	if (spine) free(c.data);
	else covers_buf_free(c.data);
	LightLock_Unlock(&covers_list_lock);
	HT("covers job leave");
	// Leave flush_due for lane_claim after resume or covers_exit. Starting a whole
	// cache rewrite here kept a canceled transfer busy through the launch drain.
}

// Run one claimed job (each counted busy by lane_claim; released here).
static BB_MENU_CODE void lane_do(cover_lane *lane, cover_job job, lane_work *w)
{
	switch (job) {
	case JOB_CARD_LIST: spine_cards_scan(); break;
	case JOB_SHELF_READ: spine_pack_read(); break;
	case JOB_SHELF_WRITE: spine_pack_write(); break;
	case JOB_MARK_CARD: case JOB_MARK_NET: logo_work(lane, w->logo, w->cached_logo); break;
	case JOB_COLOR_ONE: color_one_read(w->color); break;
	case JOB_STATE_FLUSH: covers_state_flush(); break;
	case JOB_SMALL_COVERS:
		if (!covers_own_pngs_ok) own_pngs_scan();
		if (!covers_thumbs_loaded) { HT("thumbs enter"); thumbs_load(); HT("thumbs leave"); }
		covers_thumbs_loading = false;
		LightEvent_Signal(&covers_wake);   // the other lanes held their background work meanwhile
		break;
	case JOB_DATA_PACK:
		LightLock_Lock(&lane->lock);
		if (!covers_quit && !covers_paused && osGetTime() >= __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED))
			datapack_work(datapack_fetch, datapack_stop);
		LightLock_Unlock(&lane->lock);
		covers_lock();
		covers_datapack_claimed = false;
		LightLock_Unlock(&covers_list_lock);
		break;
	case JOB_STORAGE_MIGRATE: covers_storage_migrate_work(); break;
	case JOB_COVER: case JOB_SPINE_CARD: case JOB_SPINE_NET: case JOB_FILL: lane_load(lane, w); break;
	default: return;   // JOB_NONE, and the idle jobs (lane_idle)
	}
	__atomic_sub_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
}

static cover_job lane_claim_visible(cover_lane *lane,lane_work *work)
 __attribute__((noinline)) COVERS_WORKER_SECTION("setup_claim_visible");

// the worker of one lane (arg: its index)
void covers_worker_main(void *arg)
{
 COVER_WORKER_REQUIRE_IO();
	cover_lane *lane = &covers_lanes[(int)(intptr_t)arg % COVER_LANES];
	while (!covers_quit && !__atomic_load_n(&lane->stop, __ATOMIC_ACQUIRE)) {
		// timed: a one-shot signal can be lost when two arrive together
		// (LightEvent_Signal does nothing on an already-signalled event),
		// so never rely on one to see quit
		LightEvent_WaitTimeout(&covers_wake, 100000000LL);
		for (;;) {
			while (covers_paused && !covers_quit && !__atomic_load_n(&lane->stop, __ATOMIC_ACQUIRE))
				svcSleepThread(100000000LL);
			if (covers_quit || __atomic_load_n(&lane->stop, __ATOMIC_ACQUIRE) || lane->index >= covers_lane_count)
				break;
			lane_work w;
			cover_job job = lane_claim_visible(lane, &w);
			if (job != JOB_NONE) {
				lane_do(lane,job,&w);
				covers_lane_clear_transfer(lane);
				if (job == JOB_DATA_PACK) break;   // the last thing a lane looks for: then it waits, as before
				continue;
			}
			if (w.more || lane_idle(lane))
				continue;
			break;
		}
	}
}
static void lane_record_result(cover_lane *lane,const lane_work *w,bool ok,bool retry,cover_t *c)
{
	bool spine=w->pick>=SLOTS;
	if (!spine && !ok && !retry && !w->cache_only && w->item) {
		LightLock_Lock(&covers_state_lock);
		lane->confirmed_miss=boxart_miss_known(w->item->cover_key,osGetTime());
		LightLock_Unlock(&covers_state_lock);
	}
	covers_lock();
	if (w->pick>=0 && !w->cache_only) {
		slot_t *slot=cover_slot(w->pick);
		if (slot && slot->game==w->game) slot->confirmed_miss=!ok && lane->confirmed_miss;
	}
	/* The collection skips any claimed key. A spine or a cache-only miss
	 * frees its claim without resolving whether the box art exists. */
	covers_collection_finish(covers_core->inflight[lane->index],
		!spine && ok, spine || w->cache_only || retry, !spine && lane->confirmed_miss);
	if (w->filled >= 0)
		covers_fill_finish(lane->index, ok, retry);
	else
		slot_done(w, lane->index, ok, retry, c);
}


static cover_job lane_claim_visible(cover_lane *lane,lane_work *work)
{
	covers_lock();
	cover_job job=lane_claim(lane,work);
	covers_lane_transfer(lane,job,work);
	LightLock_Unlock(&covers_list_lock);
	return job;
}
