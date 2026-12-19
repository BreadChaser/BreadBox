#include "sdk.h"
#include "bb_names.h"
#include "safefile.h"
static unsigned buffered_covers, buffered_thumbs;
static int thumb_setvbuf(FILE *f, char *buf, int mode, size_t size)
{
	if (buf && mode == _IOFBF && size == 32 * 1024) buffered_thumbs++;
	return setvbuf(f, buf, mode, size);
}
static void *cover_output(FILE *f, unsigned long long bytes)
{
	void *buffer = safe_output_buffer(f, bytes);
	assert(bytes == 128 * 1024 && buffer);
	buffered_covers++;
	return buffer;
}
static unsigned png_stat_calls;
static int test_stat_probe(const char *path, struct stat *st)
{
	if (path) {
		size_t n = strlen(path);
		if (n >= 4 && !strcasecmp(path + n - 4, ".png"))
			png_stat_calls++;
	}
	return stat(path, st);
}
#define safe_output_buffer cover_output
#define setvbuf thumb_setvbuf
#define stat(path, st) test_stat_probe((path), (st))
#include "implementation.h"
#undef stat
#undef setvbuf
#undef safe_output_buffer
#include "shelf-drain.inc"
#define L0 (&covers_lanes[0])
bool breadbox_import_pause(void){return true;}
void breadbox_import_resume(void){}
static bool cart_cover(int index,bb_cover_item *out) {assert(index==0);*out=(bb_cover_item){.title=game.title,.code=game.group,.path=game.ndiscs?game.discs[0]:NULL};
 snprintf(out->made,sizeof(out->made),"%s",game.cover_key);out->key=out->made;   /* as gba_cover_item: the key lives in the item */
 return true;}
extern int gba_boxart_candidates(const char *,const char *,char out[][256],int);
static unsigned publisher_reads;
static u8 fixture_publisher_id(const char *path)
{
 assert(path && *path);
 publisher_reads++;
 return 7;
}
static const bb_spine_art cart_spine = { .prepare_cover_dir = true, .raw_first = true, .publisher_id = fixture_publisher_id };
static const bb_system_t cart={.spine_art=&cart_spine,.id="gba",.cover_db="Nintendo - Game Boy Advance",.cover_item=cart_cover,.cover_candidates=gba_boxart_candidates};
/* A PlayStation-shaped system: bare cover keys (no "id/"), no candidate list, logos on the raw mirror. */
static const bb_spine_art disc_spine = { .raw_first = true, .library_rows = true };
static const bb_system_t disc={.spine_art=&disc_spine,.id="ps1",.cover_db="Sony - PlayStation"};
static const bb_system_t generic={.id="snes",.cover_db="Nintendo - Super Nintendo Entertainment System"};
static const bb_system_t marked={.id="mk",.logo_url=THUMB_URL "logo.png"},unmarked={.id="um",.logo_url=THUMB_URL "missing.png"};
const bb_system_t *const bb_systems[]={&cart,&generic,&marked,&unmarked};
const unsigned bb_system_count=4;
bool bb_index_get(const bb_system_t *s,int i,char *p,size_t cap,bb_entry *e) {if(s!=&generic || i)return false;snprintf(p,cap,"roms/Game.sfc");memset(e,0,sizeof(*e));strcpy(e->title,"Game");strcpy(e->cover,"Box");return true;}
static const bb_system_t gb={.id="gb",.cover_db="Nintendo - Game Boy"};   /* no folder from covers_init() */
const bb_system_t *bb_system_by_id(const char *id) {return !strcmp(id,"gba")?&cart:!strcmp(id,"gb")?&gb:NULL;}
static bool fresh;
static unsigned long long slept_ns;   /* what the code under test asked to sleep, in total: a count, not a wall-clock reading */
static void svcSleepThread(long long ns) { slept_ns+=ns;if(cancel_after && ++sleeps>=cancel_after) covers_paused=true;usleep(ns/1000); }
// curl handles: a handle that was freed must never be asked anything (an extra lane frees its handle when it aborts)
static CURL *freed_handle;
CURL *__real_curl_easy_init(void);
CURL *__wrap_curl_easy_init(void) { CURL *c = __real_curl_easy_init(); if (c == freed_handle) freed_handle = NULL; return c; }
void __real_curl_easy_cleanup(CURL *c);
void __wrap_curl_easy_cleanup(CURL *c) { __real_curl_easy_cleanup(c); freed_handle = c; }
CURLcode __real_curl_easy_getinfo(CURL *c, CURLINFO info, ...);
CURLcode __wrap_curl_easy_getinfo(CURL *c, CURLINFO info, ...)
{
 assert(!c || c != freed_handle);   /* use after free */
 va_list ap; va_start(ap, info); void *out = va_arg(ap, void *); va_end(ap);
 return __real_curl_easy_getinfo(c, info, out);
}
// the player's picture table is shared by every lane: it is only read with the state lock held
static bool user_get_checked = true;
bool __real_boxart_user_get(const char *key, long *size, long *mtime);
bool __wrap_boxart_user_get(const char *key, long *size, long *mtime)
{
 assert(!user_get_checked || covers_state_lock);   /* LightLock stub: nonzero = held */
 return __real_boxart_user_get(key, size, mtime);
}
#define USER_GET_FREE(call) (user_get_checked = false, (call) ? (user_get_checked = true, true) : (user_get_checked = true, false))
// the state file: written once per batch (when the worker is idle), never once per downloaded cover
static int state_saves;
bool __real_boxart_misses_save(const char *path, const char *stamp);
bool __wrap_boxart_misses_save(const char *path, const char *stamp) { state_saves++; return __real_boxart_misses_save(path, stamp); }
// cache files are put in place whole: counted
static int renames;
int __real_rename(const char *a, const char *b);
int __wrap_rename(const char *a, const char *b) { renames++; return __real_rename(a, b); }
// a name the cover state cannot keep (its area full even after packing)
char *__real_bb_names_copy(bb_names *n, const char *name);
char *__wrap_bb_names_copy(bb_names *n, const char *name)
{
 return strcmp(name, "test stat allocation failure") ? __real_bb_names_copy(n, name) : NULL;
}
static unsigned mkdir_calls;
int __real_mkdir(const char *path, mode_t mode);
int __wrap_mkdir(const char *path, mode_t mode) { mkdir_calls++; return __real_mkdir(path, mode); }

/* Trigger the stop while libpng is still on the lane's call stack. The decoder
 * finishes producing pixels, so covers_spine_load must discard them itself. */
static enum { NO_DECODE_STOP, PAUSE_DECODE, QUIT_DECODE } decode_stop;
void __real_png_read_end(png_structrp png, png_inforp info);
void __wrap_png_read_end(png_structrp png, png_inforp info)
{
 __real_png_read_end(png, info);
 if (decode_stop == PAUSE_DECODE) covers_paused = true;
 if (decode_stop == QUIT_DECODE) covers_quit = true;
 decode_stop = NO_DECODE_STOP;
}

static bool run_logo_job(void)
{
 lane_work w;
 covers_lock();
 lane_claim(L0, &w);
 LightLock_Unlock(&covers_list_lock);
 if (w.logo < 0) {
  assert(w.pick < 0 && w.filled < 0);
  if (w.flush) covers_busy_workers--;   // This fixture runs only the logo job.
  return false;
 }
 logo_work(L0, w.logo, w.cached_logo);
 covers_busy_workers--;
 return true;
}

static cover_record spine_fixture(const char *name)
{
	cover_record r = { .system = &cart };
	snprintf(r.path, sizeof(r.path), "roms/%s.gba", name);
	snprintf(r.key, sizeof(r.key), "gba/%s", name);
	return r;
}

static void check_logo_decode(void)
{
 spine_logo_pixels pixels = {0};
 bool refused = false;
 assert(!spine_logo_decode("damaged-logo.png", &pixels, &refused) && !pixels.data && refused);   // the picture's own fault
 refused = false;
 assert(!spine_logo_decode("transparent-logo.png", &pixels, &refused) && !pixels.data && refused);
 refused = true;
 assert(!spine_logo_decode("no-such-logo.png", &pixels, &refused) && !refused);   // not read: nothing said about the picture
 logo_refuse_from = 4096;   // libpng / zlib short of memory inside the decode (the inflate window): not the picture's fault
 refused = true;
 assert(!spine_logo_decode("large-logo.png", &pixels, &refused) && !pixels.data && !refused);
 logo_refuse_from = 0;
 spine_logo_pixels adam = {0};
 assert(spine_logo_decode("large-logo.png", &pixels, NULL));
 assert(spine_logo_decode("adam7-logo.png", &adam, NULL));
 assert(pixels.w == 176 && pixels.h == 38);
 assert(adam.w == pixels.w && adam.h == pixels.h && adam.light == pixels.light);
 size_t bytes = spine_logo_bytes(pixels.w, pixels.h);
 assert(bytes == 64 * 1024 && bytes == SPINE_LOGO_MAX_BYTES && !memcmp(adam.data, pixels.data, bytes));
 const u16 *data = (const u16 *)adam.data;
 unsigned stride = spine_logo_extent(adam.w + 2);
 assert(data[tiled(0, 1, stride)] == 0xf000 && data[tiled(1, 0, stride)] == 0xf000);
 assert(data[tiled(1, 1, stride)] == 0xf008 && data[tiled(176, 1, stride)] == 0xf008);
 assert(data[tiled(1, 38, stride)] == 0x0f08 && data[tiled(176, 38, stride)] == 0x0f08);
 free(adam.data);
 free(pixels.data);
}

static void check_bad_logo_cache(void)
{
 cover_record record = spine_fixture("Logo Damaged Cache");
 char path[PATH_LEN];
 snprintf(path, sizeof(path), BBP_SHELF_DIR "/gba/%016llx.slg3", (unsigned long long)disk_hash(&record));
 cover_t fresh_logo = {0};
 bool retry = true;
 assert(covers_spine_load(L0, &record, false, &retry, &fresh_logo) && !retry);
 assert(fresh_logo.publisher == 7);
 spine_logo_pixels seed = { .data = fresh_logo.data, .w = fresh_logo.w, .h = fresh_logo.h,
                            .light = fresh_logo.brightness, .publisher = fresh_logo.publisher };
 for (int damage = 0; damage < 3; damage++) {
  write_logo(path, &record, &seed);
  FILE *f = fopen(path, "r+b");
  assert(f && !fseek(f, -1, SEEK_END));
  if (damage == 0) {
   assert(!fseek(f, 0, SEEK_SET) && fputc('X', f) == 'X');
  } else if (damage == 1) {
   assert(!ftruncate(fileno(f), ftell(f)));
  } else {
   int byte = fgetc(f);
   assert(byte != EOF && !fseek(f, -1, SEEK_CUR) && fputc(byte ^ 1, f) != EOF);
  }
  assert(!fclose(f));
  spine_logo_pixels rejected = {0};
  assert(!read_logo(path, &record, false, &rejected) && !rejected.data);
  cover_t offline = {0};
  sw_nonet = true;
  unsigned requests = covers_attempts;
  assert(!covers_spine_load(L0, &record, false, &retry, &offline) && !retry && !offline.data);
  assert(covers_attempts == requests);
  sw_nonet = false;
 }
 unsigned requests = covers_attempts;
 cover_t repaired = {0};
 assert(covers_spine_load(L0, &record, false, &retry, &repaired) && covers_attempts == requests + 1);
 assert(repaired.publisher == seed.publisher);
 free(repaired.data);
 spine_logo_pixels loaded = {0};
 assert(read_logo(path, &record, false, &loaded));
 assert(loaded.w == seed.w && loaded.h == seed.h && loaded.publisher == seed.publisher);
 assert(!memcmp(loaded.data, seed.data, spine_logo_bytes(seed.w, seed.h)));
 free(loaded.data);
 free(seed.data);
}

static void check_legacy_logo(void)
{
 cover_record r = spine_fixture("Logo Upgrade");
 char file[PATH_LEN];
 snprintf(file, sizeof(file), BBP_SHELF_DIR "/gba/%016llx.slg2", (unsigned long long)disk_hash(&r));
 u8 bytes[128] = {0};
 spine_logo_pixels old = {.data = bytes, .w = 2, .h = 1, .publisher = 4};
 write_logo(file, &r, &old);
 FILE *f = fopen(file, "r+b");
 assert(f);
 u32 magic = SPINE_LEGACY_MAGIC;
 assert(fwrite(&magic, sizeof(magic), 1, f) == 1 && !fclose(f));
 unsigned requests = covers_attempts;
 cover_t logo = {0};
 bool retry;
 assert(covers_spine_load(L0, &r, true, &retry, &logo) && !retry);
 assert(logo.lowres && logo.publisher == 4 && covers_attempts == requests);
 free(logo.data);

 f = fopen(file, "r+b");
 assert(f && !ftruncate(fileno(f), sizeof(magic)) && !fclose(f));
 assert(!covers_spine_load(L0, &r, true, &retry, &logo) && retry && covers_attempts == requests);
 assert(covers_spine_load(L0, &r, false, &retry, &logo) && !retry);
 assert(!logo.lowres && logo.publisher == 7 && covers_attempts == requests + 1);
 free(logo.data);
 assert(covers_spine_load(L0, &r, true, &retry, &logo) && !retry);
 assert(!logo.lowres && covers_attempts == requests + 1);
 free(logo.data);
}

static void check_stop_during_logo_decode(void)
{
 cover_record record = spine_fixture("Logo Cancel Decode");
 char path[PATH_LEN];
 snprintf(path, sizeof(path), BBP_SHELF_DIR "/gba/%016llx.slg3", (unsigned long long)disk_hash(&record));
 cover_t out = {0};
 bool retry;
 unsigned reads = publisher_reads, dirs = mkdir_calls;
 int writes = renames;
 for (int stop = PAUSE_DECODE; stop <= QUIT_DECODE; stop++) {
  decode_stop = stop;
  unsigned requests = covers_attempts;
  assert(!covers_spine_load(L0, &record, false, &retry, &out));
  assert(decode_stop == NO_DECODE_STOP && covers_attempts == requests + 1);
  assert(covers_paused == (stop == PAUSE_DECODE) && covers_quit == (stop == QUIT_DECODE));
  assert(retry == covers_paused && !out.data && access(path, F_OK));
  assert(publisher_reads == reads && mkdir_calls == dirs && renames == writes);
  covers_paused = covers_quit = false;
 }
 assert(covers_spine_load(L0, &record, false, &retry, &out) && !retry && out.publisher == 7);
 assert(publisher_reads == reads + 1 && mkdir_calls == dirs + 1 && renames == writes + 1);
 free(out.data);
 spine_logo_pixels cached = {0};
 assert(read_logo(path, &record, false, &cached) && cached.publisher == 7);
 free(cached.data);
}

static void check_game_logos(void)
{
	covers_paused = false;
	covers_net_retry_at = 0;
	const struct { const char *name; unsigned asks; enum spine_logo_answer answer; } cases[] = {
		{"Logo Two Hops", 3, SPINE_LOGO_FOUND}, {"Logo Too Deep", 4, SPINE_LOGO_RETRY},
		{"Logo Self", 2, SPINE_LOGO_RETRY}, {"Logo Cycle A", 3, SPINE_LOGO_RETRY},
		{"Logo Invalid", 2, SPINE_LOGO_RETRY}, {"Logo NUL", 2, SPINE_LOGO_RETRY},
		{"Logo Dangling", 3, SPINE_LOGO_MISSING}, {"Logo Mixed", 2, SPINE_LOGO_RETRY},
		{"Logo Cut", 2, SPINE_LOGO_RETRY},
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		cover_record r = spine_fixture(cases[i].name);
		spine_logo_pixels out = {0};
		unsigned before = covers_attempts;
		assert(covers_spine_download(L0, &r, &out) == cases[i].answer);
		assert(covers_attempts == before + cases[i].asks);
		if (out.data) {
			assert(out.w == 2 && out.h == 1 && spine_logo_bytes(out.w, out.h) <= SPINE_LOGO_MAX_BYTES);
			u16 *packed = (u16 *)out.data;
			assert(packed[tiled(1, 1, 8)] == 0xf80f);
			assert((packed[tiled(1, 4, 8)] & 15) == 0);      // no outline inside the glyph
			assert(packed[tiled(1, 5, 8)] == 0xffff); // one texel below it
			free(out.data);
		}
	}

	// A bare PlayStation key is the logo's name: it is asked for (the raw mirror first), never given up on unasked.
	{
		cover_record disc_record = { .system = &disc };
		strcpy(disc_record.path, "roms/Logo PNG (USA).cue");
		strcpy(disc_record.key, "Logo PNG");
		spine_logo_pixels out = {0};
		unsigned before = covers_attempts;
		assert(covers_spine_download(L0, &disc_record, &out) == SPINE_LOGO_FOUND);
		assert(covers_attempts == before + 1 && out.data && out.w == 2 && out.h == 1);
		free(out.data);
	}

	// A release code supplies another candidate. Both candidates miss at both sources.
	cover_record r = spine_fixture("Logo Missing First");
	char table[PATH_LEN];
	snprintf(table, sizeof(table), BOXART_DIR "/gba-codes.txt");
	FILE *f = fopen(table, "w"); assert(f);
	assert(fputs("MISS\tLogo Missing Second\nTRY2\tLogo PNG\n", f) >= 0 && !fclose(f));
	strcpy(r.group, "MISS");
	r.game.group = r.group;
	cover_t result = {0};
	bool retry = true;
	unsigned before = covers_attempts;
	char marker[PATH_LEN];
	snprintf(marker, sizeof(marker), BBP_SHELF_DIR "/gba/%016llx.slg2-none", (unsigned long long)disk_hash(&r));
	assert(!covers_spine_load(L0, &r, false, &retry, &result) && !retry && covers_attempts == before + 4);
	assert(known_missing(marker, &r, time(NULL)) && !known_missing(marker, &r, time(NULL) + SPINE_MISS_TTL));
	before = covers_attempts;
	assert(!covers_spine_load(L0, &r, false, &retry, &result) && covers_attempts == before);

	strcpy(r.group, "TRY2");
	assert(covers_spine_load(L0, &r, false, &retry, &result) && covers_attempts == before + 2 && result.w == 2);
	free(result.data);
	before = covers_attempts;
	sw_nonet = true;
	assert(covers_spine_load(L0, &r, false, &retry, &result) && covers_attempts == before);
	free(result.data);
	char positive[PATH_LEN];
	snprintf(positive, sizeof(positive), BBP_SHELF_DIR "/gba/%016llx.slg3", (unsigned long long)disk_hash(&r));
	strcpy(r.path, "roms/another/Logo Missing First.gba");
	spine_logo_pixels no = {0};
	assert(!read_logo(positive, &r, false, &no) && !known_missing(marker, &r, time(NULL)));
	sw_nonet = false;

	// A logo that downloads but the decoder refuses (wider than its limit): not found, its marker written, never
	// asked for again (the Old 3DS fetched a refused 1 MB logo 12 times in one session).
	r = spine_fixture("Logo Huge");
	snprintf(marker, sizeof(marker), BBP_SHELF_DIR "/gba/%016llx.slg2-none", (unsigned long long)disk_hash(&r));
	before = covers_attempts;
	result = (cover_t){0};
	assert(!covers_spine_load(L0, &r, false, &retry, &result) && !retry && !result.data && covers_attempts > before);
	assert(known_missing(marker, &r, time(NULL)));
	before = covers_attempts;
	for (int pass = 0; pass < 3; pass++)
		assert(!covers_spine_load(L0, &r, false, &retry, &result) && !retry && covers_attempts == before);

	// A good logo that fails only for lack of memory inside the decode: no marker, asked for again on the next pass.
	r = spine_fixture("Logo Short Of Memory");
	snprintf(marker, sizeof(marker), BBP_SHELF_DIR "/gba/%016llx.slg2-none", (unsigned long long)disk_hash(&r));
	logo_refuse_from = 4096;
	result = (cover_t){0};
	assert(!covers_spine_load(L0, &r, false, &retry, &result) && retry && access(marker, F_OK));
	logo_refuse_from = 0;
	before = covers_attempts;
	assert(covers_spine_load(L0, &r, false, &retry, &result) && covers_attempts > before && result.data);
	free(result.data);

	const char *unproven[] = {"Logo Mixed", "Logo Cut", "Logo Invalid"};
	for (unsigned i = 0; i < sizeof(unproven) / sizeof(unproven[0]); i++) {
		r = spine_fixture(unproven[i]);
		snprintf(marker, sizeof(marker), BBP_SHELF_DIR "/gba/%016llx.slg2-none", (unsigned long long)disk_hash(&r));
		assert(!covers_spine_load(L0, &r, false, &retry, &result) && retry && access(marker, F_OK));
	}
	r = spine_fixture("Logo Missing Interrupted");
	snprintf(marker, sizeof(marker), BBP_SHELF_DIR "/gba/%016llx.slg2-none", (unsigned long long)disk_hash(&r));
	covers_paused = true;
	assert(!covers_spine_load(L0, &r, false, &retry, &result) && retry && access(marker, F_OK));
	covers_paused = false;
}

static void check_generated_cover_replacement(void)
{
	assert(mkdir("romfs:", 0700) == 0);
	assert(mkdir("romfs:/font", 0700) == 0);
	assert(rename("generated-font.cov", "romfs:/font/box_caps.cov") == 0);
	covers_paused = false;
	sw_nonet = false;
	covers_net_retry_at = osGetTime() + 60000;
	strcpy(game.cover_key, "Nothing Box Replacement");
	lane_work work = { .pick = 0, .game = 0, .filled = -1 };
	work.item = cover_game(work.game, &work.record);
	assert(work.item);

	bool retry = true;
	cover_t art = {0};
	assert(cover_result(L0, &work, &retry, &art));
	assert(art.publisher == BOX_COVER_GENERATED && art.w == COVER_TEX && art.lowres);
	covers_buf_free(art.data);
	slot_t *slot = &covers_slots[0];
	slot->game = work.game;
	slot->state = 3;
	slot->lowres = true;
	slot->publisher = BOX_COVER_GENERATED;
	slot->upgrading = true;
	covers_core->slot_lane[0] = 0;
	work.upgrade = true;
	covers_lanes[0].abandon = false;
	unsigned attempts = covers_attempts;
	art = (cover_t){0};
	retry = true;
	assert(!cover_result(L0, &work, &retry, &art) && retry && covers_attempts == attempts);
	slot_done(&work, 0, false, retry, &art);
	assert(slot->lowres && slot->retry_at == covers_net_retry_at);

	covers_net_retry_at = 0;
	memset(source_state, 0, sizeof(source_state));
	slot->upgrading = true;
	assert(!cover_result(L0, &work, &retry, &art) && !retry && covers_attempts > attempts);
	assert(!boxart_miss_known(work.record.key, osGetTime()));
	slot_done(&work, 0, false, retry, &art);
	assert(!slot->lowres && slot->state == 3);

	boxart_miss_add(work.record.key, osGetTime());
	work.upgrade = false;
	attempts = covers_attempts;
	assert(cover_result(L0, &work, &retry, &art) && !retry && covers_attempts == attempts);
	assert(art.publisher == BOX_COVER_GENERATED && !art.lowres);
	covers_buf_free(art.data);

	cover_t real = { .data = calloc(1, COVER_PACK_BYTES), .w = 2, .h = 2, .brightness = 128 };
	assert(real.data);
	char path[PATH_LEN];
	covers_cache_path(work.record.key, ".cv2", path, sizeof(path));
	write_cv2(path, &real);
	free(real.data);

	// A rescan makes a new local cover eligible, even for a remembered network miss.
	art = (cover_t){0};
	assert(cover_result(L0, &work, &retry, &art));
	assert(art.publisher != BOX_COVER_GENERATED && !art.lowres && art.w == 2 && art.h == 2);
	covers_buf_free(art.data);
	puts("PASS generated fronts honor backoff, terminal misses, and local covers after rescan");
}

static void check_borrowed_front_repaint(void)
{
	lane_work work = { .pick = 0, .game = 0, .filled = -1, .upgrade = true };
	work.item = cover_game(0, &work.record);
	assert(work.item);
	static uint32_t sample[256 * 256];
	cover_t donor = { .data = covers_buf_alloc(), .w = 256, .h = 256 };
	assert(donor.data);
	cover_record lending = {0};
	for (int i = 0; i < 256 * 256; i++) sample[i] = 0x862878ff;
	covers_pack(sample, 256, 256, donor.data);
	covers_offer_strap(&lending, &donor);
	assert(!covers_core->front_donor[BOX_FRONT_JEWEL]);

	for (int y = 0; y < 256; y++)
		for (int x = 0; x < 39; x++)
			sample[y * 256 + x] = y >= 185 ? 0xffffffff :
			    y >= 32 && y < 52 && x < 11 ? 0xf21a07ff : 0x080808ff;
	covers_pack(sample, 256, 256, donor.data);
	covers_offer_strap(&lending, &donor);
	const struct cover_donor *first = covers_core->front_donor[BOX_FRONT_JEWEL];
	assert(first && first->region == 1 && first->strip->rows == 183);
	assert(first->strip->foot != 0xffffffff);
	for (int y = 0; y < first->strip->rows; y++)
		for (int x = 0; x < first->strip->width; x++)
			assert(first->strip->pixels[y * first->strip->width + x] != 0xffffffff);

	// A dark frame can make the first bright rating row appear below the safe limit.
	for (int y = 185; y < 202; y++)
		for (int x = 0; x < 39; x++)
			sample[y * 256 + x] = y < 196 ? 0x080808ff : 0x202020ff;
	covers_pack(sample, 256, 256, donor.data);
	strcpy(lending.path, "Donor (USA).cue");
	covers_offer_strap(&lending, &donor);
	assert(covers_core->front_donor[BOX_FRONT_JEWEL]->region == 2);
	assert(covers_core->front_donor[BOX_FRONT_JEWEL]->strip->rows == 256 * 760 / 1000);
	cover_t returning = donor;
	returning.data = covers_buf_alloc();
	assert(returning.data);
	memcpy(returning.data, donor.data, COVER_PACK_BYTES);
	for (int y = 0; y < 256; y++) {
		int d = y - 128;
		int edge = 56 - d * d / 2200;
		for (int x = 0; x < 256; x++)
			sample[y * 256 + x] = x < 14 ? 0xd0d0d0ff : x < 34 ? 0x505050ff :
			                     x < edge ? 0xb0b0b0ff : 0xb01466ff;
	}
	covers_pack(sample, 256, 256, donor.data);
	bb_package advance = { .fallback_front = BOX_FRONT_CARTON };
	struct bb_system advance_system = { .package = &advance };
	lending.system = &advance_system;
	covers_offer_strap(&lending, &donor);
	const struct cover_donor *curved = covers_core->front_donor[BOX_FRONT_CARTON];
	assert(curved && curved->strip->rows == 256);
	assert(curved->strip->edge[128] > curved->strip->edge[0]);
	assert(curved->strip->edge[128] == curved->strip->width);
	covers_buf_free(donor.data);
	covers_paused = true;
	covers_release_logos();
	assert(!covers_core->front_donor[BOX_FRONT_JEWEL] && !covers_core->front_donor[BOX_FRONT_CARTON]);
	covers_paused = false;
	lending.system = NULL;
	covers_offer_strap(&lending, &returning);
	covers_buf_free(returning.data);
	assert(covers_core->front_donor[BOX_FRONT_JEWEL]);

	slot_t *slot = &covers_slots[0];
	*slot = (slot_t){.game = 0, .state = 3, .upgrading = true, .shown = true,
	                 .publisher = BOX_COVER_GENERATED, .brightness = BOX_FRONT_JEWEL << 2,
	                 .retry_at = osGetTime() + 60000, .last_used = covers_use_clock };
	covers_core->slot_lane[0] = 0;
	u64 next = slot->retry_at;
	unsigned attempts = covers_attempts;
	sw_nonet = true;
	slot->upgrading = false;
	assert(covers_strap_stale(slot->brightness) && covers_upgrade_due(slot));
	slot->upgrading = true;
	cover_t front = {0};
	bool retry = false;
	assert(cover_result(L0, &work, &retry, &front));
	assert(front.publisher == BOX_COVER_REPAINT && !covers_strap_stale(front.brightness));
	slot_done(&work, 0, true, retry, &front);
	assert(slot->state == 2 && slot->shown && !slot->lowres && slot->retry_at == next);
	assert(slot->publisher == BOX_COVER_GENERATED);
	assert(covers_attempts == attempts);
	covers_buf_free(slot->pixels);
	slot->pixels = NULL;
	sw_nonet = false;
	puts("PASS donor refusal, preference, rating exclusion and offline repaint");
}

int main(int argc, char **argv)
{
	covers_init();
	covers_core->spine_card_state.listed = true;   // (the card listing is the main lane's first job otherwise)
	if (argc > 1 && !strcmp(argv[1], "restart")) {   // the app started again (worker.py): the refused logo is not asked for
		cover_record r = spine_fixture("Logo Huge");
		cover_t result = {0};
		bool retry = true;
		unsigned before = covers_attempts;
		covers_paused = false;
		covers_net_retry_at = 0;
		assert(!covers_spine_load(L0, &r, false, &retry, &result) && !retry && covers_attempts == before);
		return 0;
	}
	// the Old 3DS's lanes: the first at the UI's priority, the other below it (the 3DS never ages priorities), all on core 0
	assert(creates == 2 && created_prio[0] == 0x30 && created_prio[1] == 0x31 && created_core[0] == 0 && created_core[1] == 0);
	// Curl can nest share and SSL-session operations. The SDK stub rejects taking the same lock twice.
	share_lock(NULL, CURL_LOCK_DATA_SHARE, CURL_LOCK_ACCESS_SINGLE, NULL);
	share_lock(NULL, CURL_LOCK_DATA_SSL_SESSION, CURL_LOCK_ACCESS_SINGLE, NULL);
	share_unlock(NULL, CURL_LOCK_DATA_SSL_SESSION, NULL);
	share_unlock(NULL, CURL_LOCK_DATA_SHARE, NULL);
 cover_record record;const game_t *g=cover_game(2*65536,&record);
 assert(g && !strcmp(g->title,"Game") && !strcmp(g->cover_key,"snes/Box") && !strcmp(g->discs[0],"roms/Game.sfc"));
 // Actual shared fetch/pack/cache path, including a transfer beyond the old 2s timeout.
 {
  covers_paused=false;bool retry=true;int w=0,h=0;
  u64 start=osGetTime();u32 *px=download(L0,"gba/delayed",&retry,&w,&h);
  assert(px && w==1 && h==1 && osGetTime()-start>=2500);free(px);
  char path[PATH_LEN];covers_cache_path("gba/Kirby & The Amazing Mirror (USA)",".cv2",path,sizeof(path));
  assert(!strcmp(path,"./Cache/covers/gba/Kirby _ The Amazing Mirror (USA).cv2"));
  // User PNGs are authoritative with networking disabled, even without a folder scan match.
  sw_nonet=true;strcpy(game.cover_key,"gba/Own");game.ndiscs=1;game.discs[0]="own.gba";
  cover_t own={0};bool fresh=false;
  assert(covers_worker_load_cover(L0,&game,&retry,false,false,&own,&fresh) && own.w==2 && fresh);covers_buf_free(own.data);
  assert(!access("Cache/covers/gba/Own.cv2",F_OK));
  // A system whose cover folder covers_init() does not make (Game Boy) still caches its covers: the folder is made.
  assert(access("covers/gb",F_OK));
  strcpy(game.cover_key,"gb/Own");game.discs[0]="own.gb";own=(cover_t){0};fresh=false;
  assert(covers_worker_load_cover(L0,&game,&retry,false,false,&own,&fresh) && own.w==2 && fresh);covers_buf_free(own.data);
  assert(!access("Cache/covers/gb/Own.cv2",F_OK));
  strcpy(game.cover_key,"cover");game.ndiscs=0;sw_nonet=false;covers_paused=true;
 }
 // A system's logo (not in the app): asked for once, fetched over the cover connection, cached on the SD card.
 {
  covers_thumbs_loaded=covers_own_pngs_ok=true;   // (the main lane reads the small covers first otherwise)
  int w=0,h=0;struct stat st;
  assert(!covers_logo(&cart,&w,&h) && !covers_logo(NULL,&w,&h));   // no logo_url: the generic mark
  assert(!covers_logo(&marked,&w,&h) && covers_logos[2].wanted && !covers_logos[2].have);
  sw_nonet=true;covers_paused=false;assert(run_logo_job() && !run_logo_job());assert(stat(LOGO_DIR "/mk.png",&st));   // offline: nothing fetched
  sw_nonet=false;covers_net_retry_at=0;assert(run_logo_job() && covers_logos[2].have);
  assert(!stat(LOGO_DIR "/mk.png",&st) && stat(LOGO_DIR "/mk.tmp",&st));
  const u32 *px=covers_logo(&marked,&w,&h);assert(px && w==1 && h==1 && px[0]==0xff8000ffu);
  assert(!run_logo_job());   // cached: no second request
  // the server has no picture: tried once, never again this session, nothing on the card
  assert(!covers_logo(&unmarked,&w,&h) && run_logo_job() && run_logo_job() && covers_logos[3].tried && !covers_logos[3].have && stat(LOGO_DIR "/um.png",&st));
  assert(!run_logo_job());
  // A failed decode leaves the cache intact until a replacement has been decoded.
  free(covers_logos[2].px);memset(&covers_logos[2],0,sizeof(covers_logos[2]));
  FILE *lf=fopen(LOGO_DIR "/mk.png","wb");assert(lf);fputs("not a png",lf);fclose(lf);
  // The worker can retry the download after a failed local decode.
  assert(!covers_logo(&marked,&w,&h) && covers_logos[2].wanted);
  assert(run_logo_job() && !stat(LOGO_DIR "/mk.png",&st) && !covers_logos[2].have);
  assert(!covers_logo(&marked,&w,&h) && covers_logos[2].wanted);
  // an interrupted transfer (HOME) keeps nothing and is tried again
  unsigned was_aborted=covers_aborted_count;cancel_after=1;sleeps=0;covers_logos[2].wanted=true;assert(run_logo_job() && !covers_logos[2].have && !covers_logos[2].tried);cancel_after=0;covers_aborted_count=was_aborted;
  covers_paused=true;
  for(int i=0;i<BB_MAX_SYSTEMS;i++){free(covers_logos[i].px);memset(&covers_logos[i],0,sizeof(covers_logos[i]));}
 }
assert(covers_paused);covers_resume();assert(!covers_paused);covers_get(0,NULL);assert(covers_slots[0].state==1);
	// Transient network backoff must return immediately instead of sleeping 15s.
	covers_net_retry_at=osGetTime()+15000;bool retry=true;
	cover_t c={0};
	unsigned long long asked = slept_ns;
	assert(!covers_worker_load_cover(L0, &game, &retry, false, false, &c, &fresh));
	assert(slept_ns - asked < 1000000000ULL && retry);
	covers_net_retry_at=0;
	LightLock_Lock(&covers_lanes[0].lock);
	int w,h;
	u32 *px=download(L0,"cover",&retry,&w,&h);assert(px && w==1 && h==1);free(px);
	px=download(L0,"missing",&retry,&w,&h);assert(!px && !retry && covers_last_http==404);
	px=download(L0,"error",&retry,&w,&h);assert(!px && retry && covers_last_http==503);
	cancel_after=1;sleeps=0;
	asked = slept_ns;
	px = download(L0, "slow", &retry, &w, &h);
	assert(!px && retry && covers_aborted_count == 1);
	assert(slept_ns - asked < 1000000000ULL);
	cancel_after=0;
	// the same abort on an extra lane, which frees its curl handle when it closes (it must not be asked afterwards)
	{
	 cover_lane *l1=&covers_lanes[1];
	 cancel_after=1;sleeps=0;asked=slept_ns;px=download(l1,"slow",&retry,&w,&h);
	 assert(!px && retry && !l1->easy && !covers_lane_is_open(l1) && freed_handle);
	 assert(slept_ns - asked < 1000000000ULL);
	 cancel_after=0;
	 // and it works again (a handle is made again)
	 covers_paused=false;px=download(l1,"cover",&retry,&w,&h);assert(px);free(px);covers_lane_close(l1);
	}
	LightLock_Unlock(&covers_lanes[0].lock);
	covers_stop_wait();assert(covers_paused && !covers_net_is_open() && !covers_busy_workers);
	// A cover cached by an older version shows at once; the full size one replaces it.
	{
		covers_net_retry_at=0;
		u32 *old=calloc(COVER_LEGACY_SIZE*COVER_LEGACY_SIZE,4);assert(old);
		for(int i=0;i<COVER_LEGACY_SIZE*COVER_LEGACY_SIZE;i++) old[i]=0x336699ffu;
		old[5]=0x10203000u; // transparent: flattened onto the card colour
		FILE *f=fopen("covers/cover.bin","wb");assert(f&&fwrite(old,4,COVER_LEGACY_SIZE*COVER_LEGACY_SIZE,f)==(size_t)(COVER_LEGACY_SIZE*COVER_LEGACY_SIZE));fclose(f);
		f=fopen("covers/missing.bin","wb");assert(f&&fwrite(old,4,COVER_LEGACY_SIZE*COVER_LEGACY_SIZE,f)==(size_t)(COVER_LEGACY_SIZE*COVER_LEGACY_SIZE));fclose(f);
		free(old);
		covers_paused=false;
		retry=true;cover_t lc={0};
		assert(covers_worker_load_cover(L0,&game,&retry,false,false,&lc,&fresh) && lc.lowres && lc.w==128 && lc.h==128);
		covers_buf_free(lc.data);
		struct stat st;
		assert(stat("Cache/covers/cover.cv2",&st) && !stat("covers/cover.bin",&st)); // not cached yet: still the old file only
		cover_t up={0};
		assert(upgrade_cover(L0,&game,&retry,&up,true) && !up.lowres && up.w==1 && up.h==1);
		covers_buf_free(up.data);
		assert(!stat("Cache/covers/cover.cv2",&st) && st.st_size==CV2_BYTES && !stat("covers/cover.bin",&st));
		cover_t hit={0};
		assert(covers_worker_load_cover(L0,&game,&retry,false,false,&hit,&fresh) && !hit.lowres && hit.w==1 && hit.h==1);covers_buf_free(hit.data);
		// the database has no such picture: the old one becomes final
		strcpy(game.cover_key,"missing");
		cover_t fin={0};
		assert(upgrade_cover(L0,&game,&retry,&fin,true) && !fin.lowres && fin.w==128 && fin.h==128 && !retry);
		covers_buf_free(fin.data);
		assert(!stat("Cache/covers/missing.cv2",&st) && st.st_size==CV2_BYTES && !stat("covers/missing.bin",&st));
		strcpy(game.cover_key,"cover");
		// a short or foreign cache file is never trusted
		f=fopen("Cache/covers/cover.cv2","wb");assert(f);fwrite("PCV2 short",1,10,f);fclose(f);
		cover_t bad={0};
		assert(!read_cv2("Cache/covers/cover.cv2",&bad) && !bad.data);
		// The old texture is still available if the newer cache gets damaged.
		assert(covers_worker_load_cover(L0,&game,&retry,false,false,&bad,&fresh) && bad.w==128);
		covers_buf_free(bad.data);
		covers_stop_wait();
	}
	// Box art matching, the memory of missing pictures, the player's own PNG.
	{
		covers_paused=false;covers_net_retry_at=0;covers_net_backoff=0;memset(source_state,0,sizeof(source_state));
		bool r=true;cover_t m={0};struct stat st;
		// a file called anything: found by the serial in its name; the server has no picture under the file name
		game_t odd={.cover_key="SLUS-00001 backup",.title="Odd"};
		unsigned other=covers_other_names;
		assert(fetch_cover(L0,&odd,&r,&m) && m.w==1);covers_buf_free(m.data);assert(covers_other_names==other+1);
		// the database has nothing: asked once, then remembered
		game_t none={.cover_key="Nothing Here",.title="None"};
		unsigned before=covers_attempts;r=true;m=(cover_t){0};
		assert(!fetch_cover(L0,&none,&r,&m) && !r && covers_attempts==before+2);   // both sources said so
		before=covers_attempts;unsigned skips=covers_miss_skips;r=true;
		assert(!fetch_cover(L0,&none,&r,&m) && !r && covers_attempts==before && covers_miss_skips==skips+1);
		assert(flush_due);   // written when the worker is idle: one write for any number of misses
		covers_state_flush();assert(!flush_due && !stat(COVER_STATE,&st));
		// ... also after a restart (the file is read again) ...
		boxart_misses_free();boxart_misses_load(COVER_STATE,BB_VERSION COVER_STATE_SUFFIX);
		before=covers_attempts;r=true;
		assert(!fetch_cover(L0,&none,&r,&m) && !r && covers_attempts==before);
		// ... but a rescan asks again
		covers_reset();
		before=covers_attempts;r=true;
		assert(!fetch_cover(L0,&none,&r,&m) && !r && covers_attempts==before+2);
		// no network is not "the database has none": nothing remembered, backoff doubles
		game_t down={.cover_key="Down Unit",.title="Down"};
		CURLcode dummy=0;(void)dummy;
		covers_net_backoff=0;covers_net_retry_at=0;net_failed();assert(covers_net_backoff==15000);
		net_failed();assert(covers_net_backoff==15000);   // lanes that failed together count once
		covers_net_retry_at=0;net_failed();assert(covers_net_backoff==30000);
		for(int i=0;i<10;i++) {covers_net_retry_at=0;net_failed();}
		assert(covers_net_backoff==600000);
		r=true;assert(!fetch_cover(L0,&down,&r,&m) && r); // still inside the backoff: no request
		assert(!boxart_miss_known("Down Unit",osGetTime()));
		covers_net_retry_at=0;covers_net_backoff=0;
		// the player's own picture wins over the cached download, follows changes and removal
		cover_t a={0};
		strcpy(game.cover_key,"User Override");
		remove("covers/User Override.png");
		assert(covers_worker_load_cover(L0,&game,&r,false,false,&a,&fresh) && a.w==1);covers_buf_free(a.data);              // seed a downloaded cover for this separate game
		before=covers_attempts;
		assert(rename("user.png","covers/User Override.png")==0);
		a=(cover_t){0};assert(covers_worker_load_cover(L0,&game,&r,false,false,&a,&fresh) && a.w==2 && a.h==2);covers_buf_free(a.data);
		a=(cover_t){0};assert(covers_worker_load_cover(L0,&game,&r,false,false,&a,&fresh) && a.w==2);covers_buf_free(a.data); // from the cache, marked
		assert(covers_attempts==before);
		FILE *pf=fopen("covers/User Override.png","ab");assert(pf);fputc(0,pf);fclose(pf);      // changed file
		long sz,mt;assert(USER_GET_FREE(boxart_user_get("User Override",&sz,&mt)));
		a=(cover_t){0};assert(covers_worker_load_cover(L0,&game,&r,false,false,&a,&fresh) && a.w==2);covers_buf_free(a.data);
		long sz2,mt2;assert(USER_GET_FREE(boxart_user_get("User Override",&sz2,&mt2)) && sz2==sz+1);
		remove("covers/User Override.png");                                                   // PNG removed: download again
		a=(cover_t){0};assert(covers_worker_load_cover(L0,&game,&r,false,false,&a,&fresh) && a.w==1);covers_buf_free(a.data);
		assert(covers_attempts==before+1 && !USER_GET_FREE(boxart_user_get("User Override",&sz,&mt)));
		// a PNG that cannot be read does not hide the cover
		pf=fopen("covers/User Override.png","wb");assert(pf);fputs("not a png",pf);fclose(pf);
		a=(cover_t){0};assert(covers_worker_load_cover(L0,&game,&r,false,false,&a,&fresh) && a.w==1);covers_buf_free(a.data);
		remove("covers/User Override.png");
		for(int i=0;i<SLOTS;i++) covers_slots[i].last_used=0;   // the rescan above emptied the slots: slot 0 is the oldest again
		covers_get(0,NULL);
		covers_stop_wait();
	}
	// Two sources: the libretro site, then GitHub. Fake servers; mode-p / mode-s files make one answer 404 or 503.
	{
		covers_paused=false;covers_net_retry_at=0;covers_net_backoff=0;
		struct stat st;bool r=true;cover_t m={0};
		#define MODE(role,v) do{FILE *mf=fopen("mode-" role,"w");assert(mf);fputs(v,mf);fclose(mf);}while(0)
		#define FRESH() do{memset(source_state,0,sizeof(source_state));covers_net_retry_at=0;covers_net_backoff=0;}while(0)
		// the primary has no such file, the secondary has: one cover, the secondary marked as up
		FRESH();unsigned before=covers_attempts;game_t only2={.cover_key="Only Second",.title="x"};
		assert(fetch_cover(L0,&only2,&r,&m) && m.w==1 && covers_attempts==before+2);covers_buf_free(m.data);m=(cover_t){0};
		assert(source_state[1].up && !source_state[0].up && source_state[0].bad_run==0);
		assert(!boxart_miss_known("Only Second",osGetTime()));
		// the primary has nothing (404 for everything, as on 2026-11-24): it is asked once, then the source that
		// has the pictures goes first and the primary is only asked when that one has no such file
		MODE("p","404");FRESH();
		const char *names[]={"Gone One","Gone Two","Gone Three","Gone Four"};
		before=covers_attempts;
		{game_t g={.cover_key=(char *)names[0],.title="x"};r=true;assert(fetch_cover(L0,&g,&r,&m) && covers_attempts==before+2);covers_buf_free(m.data);m=(cover_t){0};}
		for(int i=1;i<4;i++){before=covers_attempts;game_t g={.cover_key=(char *)names[i],.title="x"};r=true;assert(fetch_cover(L0,&g,&r,&m) && covers_attempts==before+1);covers_buf_free(m.data);m=(cover_t){0};}
		assert(source_state[0].asks==1 && source_state[0].hits==0 && source_state[1].hits==4);
		{int order[COVER_SOURCES];assert(source_order(order)==2 && order[0]==1 && order[1]==0);}
		// the one the pictures come from has no such file: the other is asked too, and "not found" from both is remembered
		before=covers_attempts;{game_t g={.cover_key="Nothing Anywhere",.title="x"};r=true;assert(!fetch_cover(L0,&g,&r,&m) && !r && covers_attempts==before+2 && boxart_miss_known("Nothing Anywhere",osGetTime()));}
		// a source that fails three times in a row is not asked for ten minutes
		FRESH();for(int i=0;i<3;i++)source_note(0,DL_BAD);
		assert(source_state[0].down_until>osGetTime());
		{int order[COVER_SOURCES];assert(source_order(order)==1 && order[0]==1);}
		FRESH();
		// the statistics fade: a source that has answered badly for long is trusted again as it recovers
		source_state[0].asks=64;source_state[0].hits=0;source_note(0,DL_OK);assert(source_state[0].asks<=33);
		FRESH();
		// both say "not found", and one of them has delivered pictures this session: the game is remembered
		MODE("s","404");FRESH();source_state[1].up=true;game_t both={.cover_key="Both Lack",.title="x"};r=true;
		assert(!fetch_cover(L0,&both,&r,&m) && !r && boxart_miss_known("Both Lack",osGetTime()));
		// both say "not found" but neither has delivered anything yet (a server that says 404 to everything proves
		// nothing): this session only
		FRESH();game_t unproven={.cover_key="Unproven Lack",.title="x"};r=true;
		assert(!fetch_cover(L0,&unproven,&r,&m) && !r && !boxart_miss_known("Unproven Lack",osGetTime()));
		// a source was left out (it looks down): the one that answered may be wrong, whatever it has served
		FRESH();source_state[1].up=true;source_state[0].down_until=osGetTime()+60000;game_t lone={.cover_key="Lone Lack",.title="x"};r=true;
		assert(!fetch_cover(L0,&lone,&r,&m) && !r && !boxart_miss_known("Lone Lack",osGetTime()));
		// a clean "not found" is no failure of the server: three of them do not make it look down
		FRESH();for(int i=0;i<3;i++)source_note(0,DL_MISS);
		assert(!source_state[0].down_until && !source_state[0].bad_run);
		// the picture turned up: its old "none" goes
		boxart_miss_add("Healed Key",osGetTime());assert(boxart_miss_known("Healed Key",osGetTime()));
		boxart_miss_remove("Healed Key");assert(!boxart_miss_known("Healed Key",osGetTime()));
		// one of two sources timed out (503) and the other said "not found": nothing remembered at all, nothing
		// after it either (the server may have had it)
		MODE("p","503");MODE("s","404");FRESH();game_t flaky={.cover_key="Flaky Lack",.title="x"};r=true;
		assert(!fetch_cover(L0,&flaky,&r,&m) && r && !boxart_miss_known("Flaky Lack",osGetTime()));
		// both down (503): retry, nothing remembered, the network backs off
		MODE("p","503");MODE("s","503");FRESH();game_t dead={.cover_key="Dead Pair",.title="x"};r=true;
		assert(!fetch_cover(L0,&dead,&r,&m) && r && !boxart_miss_known("Dead Pair",osGetTime()) && covers_net_backoff==15000);
		// one down, one "not found": retried, not remembered
		MODE("s","404");FRESH();game_t mixed={.cover_key="Mixed Pair",.title="x"};r=true;
		assert(!fetch_cover(L0,&mixed,&r,&m) && r && !boxart_miss_known("Mixed Pair",osGetTime()));
		MODE("p","ok");MODE("s","ok");FRESH();
		// an HTML page or a Git LFS pointer with status 200 is not a picture: nothing cached, nothing remembered
		const char *bad[]={"Html Page","Lfs Pointer","Link Evil"};
		for(int i=0;i<3;i++){
			FRESH();game_t g={.cover_key=(char *)bad[i],.title="x"};r=true;char cp[PATH_LEN];
			covers_cache_path(bad[i],".cv2",cp,sizeof(cp));
			assert(!fetch_cover(L0,&g,&r,&m) && r && !m.data && stat(BBP_COVERS_DOWNLOAD_FILE,&st) && stat(cp,&st) && !boxart_miss_known(bad[i],osGetTime()));
		}
		// a git symlink (a few bytes naming the real file) is followed
		FRESH();game_t link={.cover_key="Link Source",.title="x"};r=true;
		assert(fetch_cover(L0,&link,&r,&m) && m.w==1);covers_buf_free(m.data);m=(cover_t){0};
		// a link to itself, or A -> B -> A: three requests to the second source (the hop limit), then "not a picture"
		const char *loops[]={"Self Link","Loop A"};
		for(int i=0;i<2;i++){
			FRESH();game_t g={.cover_key=(char *)loops[i],.title="x"};r=true;before=covers_attempts;
			assert(!fetch_cover(L0,&g,&r,&m) && r && covers_attempts==before+1+3 && !boxart_miss_known(loops[i],osGetTime()));
		}
		// state written before this build (stamp of another version/layout): "not found" marks dropped once, the player's pictures stay
		{
			boxart_misses_free();
			FILE *sf=fopen(COVER_STATE,"w");assert(sf);
			fprintf(sf,"#boxart %s\nM %llu Poisoned Game\nU 5 6 Own Pic\n",BB_VERSION,(unsigned long long)osGetTime());fclose(sf);
			boxart_misses_load(COVER_STATE,BB_VERSION COVER_STATE_SUFFIX);
			long sz,mt;assert(!boxart_miss_known("Poisoned Game",osGetTime()) && USER_GET_FREE(boxart_user_get("Own Pic",&sz,&mt)) && sz==5);
			boxart_miss_add("New Miss",osGetTime());assert(boxart_misses_save(COVER_STATE,BB_VERSION COVER_STATE_SUFFIX));
			boxart_misses_free();boxart_misses_load(COVER_STATE,BB_VERSION COVER_STATE_SUFFIX);
			assert(boxart_miss_known("New Miss",osGetTime()));   // a state of this build keeps its marks
		}
		covers_stop_wait();
	}
	check_game_logos();
	check_logo_decode();
	check_bad_logo_cache();
	check_legacy_logo();
	check_stop_during_logo_decode();
	covers_stop_wait();
	// HOME restore must not release an in-progress incremental publication.
	covers_resume();covers_library_begin();assert(covers_paused);
	on_apt(APTHOOK_ONSUSPEND,NULL);on_apt(APTHOOK_ONRESTORE,NULL);
	assert(covers_paused);covers_library_end();assert(!covers_paused);covers_stop_wait();
	blocked=true;covers_resume();assert(covers_paused);blocked=false;
	on_apt(APTHOOK_ONSUSPEND,NULL);on_apt(APTHOOK_ONSLEEP,NULL);
	on_apt(APTHOOK_ONRESTORE,NULL);on_apt(APTHOOK_ONWAKEUP,NULL);assert(covers_paused); // gameplay stays stopped
	covers_resume();on_apt(APTHOOK_ONSUSPEND,NULL);on_apt(APTHOOK_ONSLEEP,NULL);
	on_apt(APTHOOK_ONRESTORE,NULL);assert(covers_paused);on_apt(APTHOOK_ONWAKEUP,NULL);assert(!covers_paused);
	for(int i=0;i<SLOTS;i++) covers_slots[i].last_used=0; // transaction emptied the queue
	assert(covers_refresh(0));assert(covers_slots[0].refresh && covers_slots[0].state==1);
	covers_slots[0].pixels=malloc(COVER_PACK_BYTES);covers_slots[0].state=3;covers_slots[0].lowres=true;
	// the player's PNG list (made at a return) does not ride through the game: listed again after it
	covers_lock();free(covers_own_pngs);covers_own_pngs=malloc(2*sizeof(u64));covers_nown_pngs=2;covers_own_pngs_ok=true;LightLock_Unlock(&covers_list_lock);
	assert(covers_own_pngs);
	covers_release_gpu();assert(!covers_slots[0].pixels && covers_slots[0].state==1 && !covers_slots[0].lowres);
	assert(!covers_own_pngs && !covers_nown_pngs && !covers_own_pngs_ok);
	// Launch releases the GPU cache. A background publication can be draining
	// while the player re-enters Library; its eventual end must honor that resume.
	for (int model=0;model<2;model++) {
		g_new3ds=model;
		covers_resume();
		covers_library_begin();covers_library_end();
		assert(!covers_get(0,NULL));
		slot_t *live=NULL;for(int i=0;i<SLOTS;i++)if(covers_slots[i].game==0)live=&covers_slots[i];assert(live);
		live->pixels=calloc(1,COVER_PACK_BYTES);assert(live->pixels);
		live->w=live->h=32;live->state=2;
		covers_pump();video_pre_draw();assert(covers_full(0));
		live->retry_at=osGetTime()+15000;unsigned epoch=gpu_generation;
		covers_stop_wait();covers_release_gpu();assert(!live->tex_ok && !live->shown);
		assert(gpu_generation==epoch+1 && live->state==1);
		live->retry_at=0; // fixture permits the next decode; release preserves network backoff on New
		// Favorite/sort rebuilt the catalog during the return drain: the old
		// generation predicate no longer asks for a rebuild on the next frame.
		covers_resume();covers_busy_workers=1;assert(!cover_drain(true) && covers_paused);
		assert(!cover_drain(false) && !covers_paused && !cover_drain_pending);
		covers_busy_workers=0;covers_stop_wait();
		// A deferred reader is still draining when the visible menu resumes.
		covers_busy_workers=1;assert(!covers_library_try_begin() && try_open && covers_paused);
		covers_resume();covers_busy_workers=0;
		assert(covers_library_try_begin());covers_library_end();
		printf("lifecycle model=%d paused=%d depth=%u pending=%d\n",model,(int)covers_paused,library_changes,try_open);
		assert(!covers_paused && !library_changes && !try_open);
		assert(!covers_get(0,NULL));
		for(int i=0;i<SLOTS;i++)if(covers_slots[i].game==0)live=&covers_slots[i];
		assert(live->state==1);
		bool retry=true,fresh=false;cover_t c={0};
		assert(covers_worker_load_cover(L0,&game,&retry,false,false,&c,&fresh));
		live->pixels=c.data;live->w=c.w;live->h=c.h;live->state=2;
		covers_pump();video_pre_draw();Tex3DS_SubTexture sub;
		C3D_Tex *tex=covers_get(0,&sub);
		assert(tex && tex->data && live->tex_ok && live->shown && covers_full(0));
		covers_stop_wait();covers_release_gpu();
		assert(!cover_drain(false) && covers_paused); // an idle owner never resumes gameplay
		live->pixels=calloc(1,COVER_PACK_BYTES);assert(live->pixels);
		live->state=2;live->lowres=true;u8 *decoded=live->pixels;
		covers_release_gpu();
		if(model)assert(live->pixels==decoded && live->state==2 && !live->lowres);
		else assert(!live->pixels && live->state==1 && !live->lowres);
	}
	g_new3ds=false;
	assert(!covers_refresh(-1) && !covers_refresh(1));
	// Small covers: made from a cover, saved, read back the same; a damaged
	// file gives what was whole and is written again; a player's PNG is found
	// by the folder listing (no lookup for the others).
	{
		covers_paused=false;
		covers_thumbs_free();covers_thumbs_loaded=true;
		cover_t one = { .data = malloc(COVER_PACK_BYTES), .w = 200, .h = 180 };
		memset(one.data,0x5a,COVER_PACK_BYTES);
		thumb_make(game.cover_key,&one,false);assert(covers_nthumbs==1 && covers_thumbs_dirty);
		u8 first[COVER_THUMB_BYTES];memcpy(first,covers_thumbs[0]->px,sizeof(first));
		assert(covers_thumbs[0]->w==200 && covers_thumbs[0]->h==180);
		memset(one.data,0x11,COVER_PACK_BYTES);
		thumb_make(game.cover_key,&one,false);assert(!memcmp(first,covers_thumbs[0]->px,sizeof(first)));   // kept
		thumb_make("other",&one,true);assert(covers_nthumbs==2);
		thumbs_save();assert(!covers_thumbs_dirty);
		covers_thumbs_free();assert(!covers_nthumbs);
		assert(thumbs_load() && covers_nthumbs==2 && !covers_thumbs_dirty);
		int k=covers_thumb_find(covers_name_hash(game.cover_key));assert(k>=0 && !memcmp(first,covers_thumbs[k]->px,sizeof(first)));
		// cut the file in the middle of the second record
		FILE *f=fopen(THUMB_FILE,"r+b");assert(f);assert(!ftruncate(fileno(f),sizeof(thumb_head_t)+sizeof(thumb_t)+100));fclose(f);
		covers_thumbs_free();assert(thumbs_load() && covers_nthumbs==1 && covers_thumbs_dirty);
		thumbs_save();covers_thumbs_free();assert(thumbs_load() && covers_nthumbs==1 && !covers_thumbs_dirty);
		// a pause stops the reading: nothing half-read stays
		covers_thumbs_free();covers_paused=true;assert(!thumbs_load() && !covers_nthumbs && !covers_thumbs_loaded);covers_paused=false;
		covers_buf_free(one.data);
		f=fopen(COVER_DIR "/cover.png","wb");fputs("x",f);fclose(f);
		own_pngs_scan();assert(covers_own_pngs_ok && covers_nown_pngs==1 && own_png_maybe("cover") && !own_png_maybe("other"));
		remove(COVER_DIR "/cover.png");own_pngs_scan();assert(!own_png_maybe("cover"));
		remove(THUMB_FILE);
	}
	// Multi-system custom PNG lookup: 0 stat() probes when none exist, full support for Covers/<sys>/,
	// <rom_dir>/, <rom_dir>/covers/, multi-db GB/GBC keys, and rescan cache invalidation.
	{
		covers_paused = false;
		mkdir("roms", 0777);
		mkdir("roms/gba-fast", 0777);
		mkdir("roms/gba-local", 0777);
		mkdir("roms/gba-sub", 0777);
		mkdir("roms/gba-sub/covers", 0777);
		mkdir(COVER_DIR "/gba", 0777);
		mkdir(COVER_DIR "/gb", 0777);

		// Copy own.png helper (2x2 RGBA PNG) into custom PNG locations.
		FILE *src_png = fopen("own.png", "rb");
		assert(src_png);
		u8 png_bytes[512];
		size_t png_len = fread(png_bytes, 1, sizeof(png_bytes), src_png);
		fclose(src_png);
		assert(png_len > 8);

		// Pre-populate cached .cv2 for two GBA games with 0 custom PNGs.
		cover_t seed = { .data = calloc(1, COVER_PACK_BYTES), .w = 64, .h = 64 };
		assert(seed.data);
		char cv2_path[PATH_LEN];
		covers_cache_path("gba/Fast1", ".cv2", cv2_path, sizeof(cv2_path));
		write_cv2(cv2_path, &seed);
		covers_cache_path("gba/Fast2", ".cv2", cv2_path, sizeof(cv2_path));
		write_cv2(cv2_path, &seed);
		free(seed.data);

		own_pngs_scan();
		assert(covers_own_pngs_ok && !own_png_maybe("gba/Fast1") && !own_png_maybe("gba/Fast2"));

		// Load both GBA games from .cv2: ZERO .png stat() probes!
		game_t gba_g = game;
		char gba_disc[PATH_LEN];
		gba_g.ndiscs = 1;
		gba_g.discs[0] = gba_disc;
		bool retry = true, fsh = false;
		cover_t got = {0};

		png_stat_calls = 0;
		strcpy(gba_g.cover_key, "gba/Fast1");
		strcpy(gba_disc, "roms/gba-fast/Fast1.gba");
		assert(covers_worker_load_cover(L0, &gba_g, &retry, false, true, &got, &fsh));
		assert(got.w == 64 && got.h == 64 && png_stat_calls == 0);
		covers_buf_free(got.data); got = (cover_t){0};

		strcpy(gba_g.cover_key, "gba/Fast2");
		strcpy(gba_disc, "roms/gba-fast/Fast2.gba");
		assert(covers_worker_load_cover(L0, &gba_g, &retry, false, true, &got, &fsh));
		assert(got.w == 64 && got.h == 64 && png_stat_calls == 0);
		covers_buf_free(got.data); got = (cover_t){0};

		// Custom PNG in Covers/gba/ IS found and decoded (2x2).
		FILE *f = fopen(COVER_DIR "/gba/CustomShared.png", "wb");
		assert(f && fwrite(png_bytes, 1, png_len, f) == png_len && !fclose(f));
		// Multi-db GB/GBC custom PNG in Covers/gb/ resolves both gb/0/ and gb/1/.
		f = fopen(COVER_DIR "/gb/Pocket Monster.png", "wb");
		assert(f && fwrite(png_bytes, 1, png_len, f) == png_len && !fclose(f));
		own_pngs_scan();
		assert(own_png_maybe("gba/CustomShared") && !own_png_maybe("gba/Fast1"));
		assert(own_png_maybe("gb/0/Pocket Monster") && own_png_maybe("gb/1/Pocket Monster"));
		assert(!own_png_maybe("gb/0/Missing") && !own_png_maybe("gb/1/Missing"));

		strcpy(gba_g.cover_key, "gba/CustomShared");
		strcpy(gba_disc, "roms/gba-fast/CustomShared.gba");
		fsh = false;
		assert(covers_worker_load_cover(L0, &gba_g, &retry, false, true, &got, &fsh));
		assert(got.w == 2 && got.h == 2 && fsh);
		covers_buf_free(got.data); got = (cover_t){0};

		// Custom PNG beside the ROM (<rom_dir>/<stem>.png).
		f = fopen("roms/gba-local/Beside.png", "wb");
		assert(f && fwrite(png_bytes, 1, png_len, f) == png_len && !fclose(f));
		strcpy(gba_g.cover_key, "gba/Beside");
		strcpy(gba_disc, "roms/gba-local/Beside.gba");
		fsh = false;
		assert(covers_worker_load_cover(L0, &gba_g, &retry, false, true, &got, &fsh));
		assert(got.w == 2 && got.h == 2 && fsh);
		covers_buf_free(got.data); got = (cover_t){0};

		// Custom PNG in <rom_dir>/covers/<stem>.png.
		f = fopen("roms/gba-sub/covers/InCovers.png", "wb");
		assert(f && fwrite(png_bytes, 1, png_len, f) == png_len && !fclose(f));
		strcpy(gba_g.cover_key, "gba/InCovers");
		strcpy(gba_disc, "roms/gba-sub/InCovers.gba");
		fsh = false;
		assert(covers_worker_load_cover(L0, &gba_g, &retry, false, true, &got, &fsh));
		assert(got.w == 2 && got.h == 2 && fsh);
		covers_buf_free(got.data); got = (cover_t){0};

		// Rescan clears the ROM directory cache and detects a newly added ROM-adjacent PNG.
		// Warm cache for roms/gba-fast (currently 0 PNGs), then drop Fast2.png there.
		char probe_own[PATH_LEN];
		assert(!own_png_find("gba/Fast2", "roms/gba-fast/Fast2.gba", probe_own, sizeof(probe_own)));
		f = fopen("roms/gba-fast/Fast2.png", "wb");
		assert(f && fwrite(png_bytes, 1, png_len, f) == png_len && !fclose(f));
		assert(!own_png_find("gba/Fast2", "roms/gba-fast/Fast2.gba", probe_own, sizeof(probe_own)));
		own_pngs_scan();
		strcpy(gba_g.cover_key, "gba/Fast2");
		strcpy(gba_disc, "roms/gba-fast/Fast2.gba");
		fsh = false;
		assert(covers_worker_load_cover(L0, &gba_g, &retry, false, true, &got, &fsh));
		assert(got.w == 2 && got.h == 2 && fsh);
		covers_buf_free(got.data);

		remove(COVER_DIR "/gba/CustomShared.png");
		remove(COVER_DIR "/gb/Pocket Monster.png");
		remove("roms/gba-local/Beside.png");
		remove("roms/gba-sub/covers/InCovers.png");
		remove("roms/gba-fast/Fast2.png");

		// Uppercase FAT32 system drop folder (Covers/GBA/<name>.png) is indexed case-insensitively.
		assert(rmdir(COVER_DIR "/gba") == 0);
		mkdir(COVER_DIR "/GBA", 0777);
		f = fopen(COVER_DIR "/GBA/UpperFolder.png", "wb");
		assert(f && fwrite(png_bytes, 1, png_len, f) == png_len && !fclose(f));
		own_pngs_scan();
		assert(own_png_maybe("gba/UpperFolder") && !own_png_maybe("gba/Fast1"));
		// Simulate FAT32 case-insensitive path resolution without re-scanning.
		assert(symlink("GBA", COVER_DIR "/gba") == 0);
		strcpy(gba_g.cover_key, "gba/UpperFolder");
		strcpy(gba_disc, "roms/gba-fast/UpperFolder.gba");
		fsh = false; got = (cover_t){0};
		assert(covers_worker_load_cover(L0, &gba_g, &retry, false, true, &got, &fsh));
		assert(got.w == 2 && got.h == 2 && fsh);
		covers_buf_free(got.data);
		assert(unlink(COVER_DIR "/gba") == 0);
		remove(COVER_DIR "/GBA/UpperFolder.png");
		assert(rmdir(COVER_DIR "/GBA") == 0);
		mkdir(COVER_DIR "/gba", 0777);
		own_pngs_scan();
	}
	// Buffered thumbs.pk save (> 32 KiB across retail titles) and 3-minute state flush coalescing.
	{
		static const char *const titles[8] = {
			"Crash Bandicoot (USA)", "Crash Team Racing (USA)", "Spyro the Dragon (USA)",
			"Final Fantasy VII (USA)", "Metroid Fusion (USA)", "Castlevania - Aria of Sorrow (USA)",
			"Super Mario Bros. 3 (USA)", "The Legend of Zelda - Link's Awakening DX (USA)"
		};
		covers_paused = false;
		covers_thumbs_free();
		covers_thumbs_loaded = true;
		cover_t pic = { .data = malloc(COVER_PACK_BYTES), .w = 200, .h = 200 };
		assert(pic.data);
		u8 expect[40][COVER_THUMB_BYTES];
		char key[96];
		for (int i = 0; i < 40; i++) {
			snprintf(key, sizeof(key), "%s (Disc %d)", titles[i % 8], i / 8 + 1);
			memset(pic.data, (unsigned char)(0x21 + i * 5), COVER_PACK_BYTES);
			thumb_make(key, &pic, true);
			int idx = covers_thumb_find(covers_name_hash(key));
			assert(idx >= 0);
			memcpy(expect[i], covers_thumbs[idx]->px, COVER_THUMB_BYTES);
		}
		assert(covers_nthumbs == 40 && covers_thumbs_dirty);
		unsigned before_vbuf = buffered_thumbs;
		thumbs_save();
		assert(!covers_thumbs_dirty && buffered_thumbs == before_vbuf + 1);
		covers_thumbs_free();
		assert(thumbs_load() && covers_nthumbs == 40 && !covers_thumbs_dirty && buffered_thumbs == before_vbuf + 2);
		for (int i = 0; i < 40; i++) {
			snprintf(key, sizeof(key), "%s (Disc %d)", titles[i % 8], i / 8 + 1);
			int idx = covers_thumb_find(covers_name_hash(key));
			assert(idx >= 0 && !memcmp(expect[i], covers_thumbs[idx]->px, COVER_THUMB_BYTES));
		}
		// Pause during buffered save aborts cleanly, keeps dirty set, and releases the 32 KiB buffer.
		covers_paused = true;
		thumbs_save();
		assert(covers_thumbs_dirty && buffered_thumbs == before_vbuf + 3);
		covers_paused = false;
		covers_thumbs_free();
		covers_buf_free(pic.data);
		remove(THUMB_FILE);
		// Periodic state.txt flush waits at least 3 minutes during long fills.
		_Static_assert(COVER_STATE_FLUSH_MS >= 180000, "state flush coalesces for at least 3 minutes");
		covers_state_flush();
		u64 now = osGetTime();
		state_later();
		u64 due = __atomic_load_n(&flush_due, __ATOMIC_RELAXED);
		assert(due >= now + 180000);
		covers_state_flush();
	}
	// HOME during a cover download (one helper for Home and the Library): held back while a worker is busy;
	// a press waits for the workers to stop, then goes to the HOME Menu itself; idle, HOME is simply allowed
	{
		home_jumps = 0; home_rejected = false;
		assert(!covers_home_frame() && home_allowed && !home_jumps);
		__atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		assert(!covers_home_frame() && !home_allowed);
		home_rejected = true;
		assert(!covers_home_frame() && !home_jumps && !home_allowed);   // pressed: the download is still under way
		assert(!covers_home_frame() && !home_jumps && !home_allowed);   // held, the press remembered
		__atomic_sub_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
		assert(covers_home_frame() && home_jumps == 1 && home_allowed);
		assert(!covers_home_frame() && home_jumps == 1 && home_allowed);
	}
	// Five covers downloaded one after another write the state file ZERO times (the hit rates and the cleared picture
	// marks are only due: one write when the worker is idle), not once per cover.
	{
		covers_paused=false;covers_net_retry_at=0;covers_net_backoff=0;memset(source_state,0,sizeof(source_state));
		covers_state_flush();   // nothing owed from the tests before
		int saves=state_saves;
		const char *keys[]={"B4 One","B4 Two","B4 Three","B4 Four","B4 Five"};
		for(int i=0;i<5;i++){
			game_t g={.cover_key=(char *)keys[i],.title="x"};bool r=true,f=false;cover_t c={0};
			assert(covers_worker_load_cover(L0,&g,&r,false,false,&c,&f) && f);covers_buf_free(c.data);
		}
		assert(state_saves==saves && flush_due);   // owed, not written
		covers_state_flush();
		assert(state_saves==saves+1 && !flush_due);   // one write for the whole batch
		covers_stop_wait();
	}
	// The pencil dots: only while a cover is on its way (a slot waits or loads) and the network is answering.
	{
		covers_paused=false;covers_net_retry_at=0;covers_online_note();covers_core->offline_frames=0;
		assert(!covers_arriving(777));                                  // not asked for
		covers_slots[5].game=777;covers_slots[5].state=1;
		int phase=covers_arriving(777);assert(phase>=1 && phase<=COVER_WAIT_STEPS);   // waiting
		covers_slots[5].state=5;assert(covers_arriving(777));           // loading
		covers_slots[5].state=2;assert(!covers_arriving(777));          // its picture is made: the cover shows next
		covers_slots[5].state=3;assert(!covers_arriving(777));          // shown
		covers_slots[5].state=4;assert(!covers_arriving(777));          // none exists: the plain face, no dots
		covers_slots[5].state=1;
		covers_net_retry_at=osGetTime()+60000;assert(!covers_arriving(777));   // the network is not answering: no false promise
		covers_net_retry_at=0;covers_core->offline_now=true;assert(!covers_arriving(777));
		covers_core->offline_now=false;assert(covers_arriving(777));
		covers_slots[5].game=-1;covers_slots[5].state=0;
		// the one "no internet" note: three seconds, once a session; a server's trouble is not "no internet"
		assert(!covers_offline_frames());
		trouble_note(CURLE_OPERATION_TIMEDOUT);trouble_note(CURLE_RECV_ERROR);assert(!covers_offline_frames() && !covers_core->offline_now);
		trouble_note(CURLE_COULDNT_CONNECT);assert(covers_core->offline_now);
		int shown=0;while(covers_offline_frames())shown++;assert(shown==COVER_OFFLINE_FRAMES);
		covers_online_note();assert(!covers_core->offline_now);         // a picture came
		trouble_note(CURLE_COULDNT_RESOLVE_HOST);assert(covers_core->offline_now && !covers_offline_frames());   // offline again: not shown again
		covers_online_note();
	}
	// a cache file is written whole under a name of its own and put in place; nothing is left behind
	{
		cover_t c={.data=calloc(1,COVER_PACK_BYTES),.w=4,.h=4};assert(c.data);
		struct stat st;int before=renames;unsigned writes_before=buffered_covers;
		write_cv2("Cache/covers/atomic.cv2",&c);
		assert(renames==before+1 && !stat("Cache/covers/atomic.cv2",&st) && st.st_size==CV2_BYTES);
		write_cv2("Cache/covers/atomic.cv2",&c);   // over an existing one (the card cannot rename over a file)
		assert(buffered_covers==writes_before+2);
		assert(renames==before+2 && !stat("Cache/covers/atomic.cv2",&st) && st.st_size==CV2_BYTES);
		DIR *d=opendir(BBP_COVER_CACHE_DIR);struct dirent *e;int tmps=0;
		while((e=readdir(d)))if(strstr(e->d_name,".tmp") && strcmp(e->d_name,"download.tmp"))tmps++;
		closedir(d);assert(!tmps);
		covers_buf_free(c.data);
	}
	// A game starts: the extra lane's thread, every curl handle, the TLS session cache, the shelf's wish list and
	// the fill all go (the Old 3DS has under 1 MB of largest free block in game); the library brings them back.
	{
		fake_threads=true;covers_paused=true;covers_busy_workers=0;
		for(int i=0;i<COVER_LANES;i++)workers[i]=NULL;
		covers_lanes_start();assert(workers[0] && workers[1] && !workers[2]);
		int ids[3]={0,1,2};
		covers_lock();covers_hint_set(ids,3);LightLock_Unlock(&covers_list_lock);
		assert(covers_hint_list && covers_core->fill_p);
		covers_share_open();
		for(int i=0;i<COVER_LANES;i++)covers_lane_free(&covers_lanes[i]);   // (what earlier parts of the test left)
		covers_lanes[0].easy=curl_easy_init();covers_lanes[1].easy=curl_easy_init();assert(covers_curl_share);
		unsigned freed=freed_threads;
		covers_release_gpu();
		assert(!workers[1] && workers[0] && freed_threads==freed+1 && covers_lanes[1].stop);
		assert(!covers_hint_list && !covers_core->fill_p && !covers_lanes[0].easy && !covers_lanes[1].easy && !covers_curl_share);
		covers_resume();   // the library is back
		assert(workers[1] && !covers_lanes[1].stop && covers_curl_share && !covers_paused);
		covers_stop_wait();
		// a lane that is busy is not torn down under its job
		covers_busy_workers=1;freed=freed_threads;covers_release_gpu();assert(workers[1] && freed_threads==freed);covers_busy_workers=0;
		for(int i=0;i<COVER_LANES;i++)workers[i]=NULL;
		fake_threads=false;covers_paused=true;
	}
	// The fixed boot table keeps its first 32 entries and drops later stats.
	uint32_t a, b;
	boxart_stat_set("existing stat", 7, 9);
	for (int i = 0; i < 31; i++) {
		char stat[32];
		snprintf(stat, sizeof(stat), "reserved stat %02d", i);
		boxart_stat_set(stat, (uint32_t)i, (uint32_t)i + 1);
	}
	boxart_stat_set("stat table overflow", 1, 2);
	assert(boxart_stat_get("existing stat", &a, &b) && a == 7 && b == 9);
	assert(!boxart_stat_get("stat table overflow", &a, &b));
	check_generated_cover_replacement();
	check_borrowed_front_repaint();
	assert(covers_core->front_donor[BOX_FRONT_JEWEL] || covers_core->front_donor[BOX_FRONT_CARTON]);
	assert(covers_exit());
	assert(!covers_core && !covers_slots && !covers_tslots);
	puts("PASS small covers, remote covers, core0 priority, backoff, HTTPS driver cancellation, HTTP retries, nested APT gameplay pause, HOME held during downloads");
}

bool bb_update_installing(void){return false;}
bool bb_update_committed(void){return false;}
bool bb_update_net_busy(void){return false;}
bool bb_update_net_stop(void){return true;}
