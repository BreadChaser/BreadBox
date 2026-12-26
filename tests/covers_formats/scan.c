/* Host test for custom cover discovery (.png > .jpg > .jpeg > .bmp) across all systems,
 * case-insensitive extensions, multi-disc .m3u/disc-1 matching, GB/GBC multi-DB,
 * and cache invalidation when switching/editing/removing custom covers. */
#define BB_COVER_MULTIDB
#include <pthread.h>
#include "../app/covers/sdk.h"
#include "bb_names.h"
#include "safefile.h"
#include "../app/covers/implementation.h"
bool bb_update_installing(void) { return false; }
bool bb_update_committed(void) { return false; }
bool bb_update_net_busy(void) { return false; }
bool bb_update_net_stop(void) { return false; }

bool breadbox_import_pause(void) { return true; }
void breadbox_import_resume(void) {}
static void svcSleepThread(long long ns) { (void)ns; }

static const bb_system_t sys_gba = { .id = "gba", .cover_db = "Nintendo - Game Boy Advance" };
static const char *const gb_exts[] = { ".gb", ".gbc", NULL };
static const bb_system_t sys_gb = { .id = "gb", .cover_db = "Nintendo - Game Boy|Nintendo - Game Boy Color", .extensions = gb_exts };
static const bb_system_t sys_nes = { .id = "nes", .cover_db = "Nintendo - Nintendo Entertainment System" };
static const bb_spine_art ps1_spine = { .raw_first = true, .library_rows = true };
static const bb_system_t sys_ps1 = { .id = "ps1", .cover_db = "Sony - PlayStation", .spine_art = &ps1_spine };
static const bb_system_t sys_snes = { .id = "snes", .cover_db = "Nintendo - Super Nintendo Entertainment System" };
static const bb_system_t sys_nds = { .id = "nds", .cover_db = "Nintendo - Nintendo DS" };
const bb_system_t *const bb_systems[] = { &sys_ps1, &sys_gba, &sys_gb, &sys_nes, &sys_snes, &sys_nds };
const unsigned bb_system_count = 6;
bool bb_index_get(const bb_system_t *s, int i, char *p, size_t cap, bb_entry *e)
{
	(void)s; (void)i; (void)p; (void)cap; (void)e;
	return false;
}
const bb_system_t *bb_system_by_id(const char *id)
{
	if (!strcmp(id, "gba")) return &sys_gba;
	if (!strcmp(id, "gb")) return &sys_gb;
	if (!strcmp(id, "nes")) return &sys_nes;
	if (!strcmp(id, "ps1")) return &sys_ps1;
	if (!strcmp(id, "snes")) return &sys_snes;
	if (!strcmp(id, "nds")) return &sys_nds;
	return NULL;
}

static void touch_file(const char *path, const char *data)
{
	FILE *f = fopen(path, "wb");
	assert(f);
	size_t n = strlen(data);
	assert(fwrite(data, 1, n, f) == n);
	assert(fclose(f) == 0);
}

static void copy_f(const char *src, const char *dst)
{
	FILE *in = fopen(src, "rb"), *out = fopen(dst, "wb");
	assert(in && out);
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
		assert(fwrite(buf, 1, n, out) == n);
	fclose(in);
	fclose(out);
}

static void mk_dir(const char *path)
{
	mkdir(path, 0777);
}

/* Simulate launch while the card is in a read. No subsequent read may
 * start, even if this one was the last chunk before the next MCU row. */
static int *pending_drop;
static unsigned until_launch;
static double launched;
static double clock_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000. + t.tv_nsec / 1e6;
}
size_t __real_fread(void *,size_t,size_t,FILE *);
size_t __wrap_fread(void *buf,size_t size,size_t n,FILE *f)
{
	if (until_launch && size * n >= 512 && !--until_launch) {
		assert(size * n <= 65536);
		launched = clock_ms();
		if (pending_drop) __atomic_store_n(pending_drop, 1, __ATOMIC_RELEASE);
		else covers_paused = true;
		usleep(20000);
	}
	return __real_fread(buf,size,n,f);
}
static void *scan_face(void *arg)
{
	int max = *(int *)arg, w, h, stop = 0;
	u32 *px = box_scan("scan.jpg", max, &w, &h, &stop);
	assert(px && w == max);
	free(px);
	return NULL;
}

static void launch_scans(void)
{
	const char *files[] = {"stop.jpg", "stop.bmp", "stop.png"};
	int sizes[] = {COVER_TEX, SPINE_LOGO_W, COVER_TEX / 2};
	for (int i = 0; i < 3; i++) for (int face = 0; face < 3; face++) {
		int drop = 0, w, h;
		pending_drop = face == BOX_BACK ? &drop : NULL;
		until_launch = 2;
		assert(!box_scan(files[i], sizes[face], &w, &h, pending_drop));
		double ms = clock_ms() - launched;
		assert(!until_launch && (drop || covers_paused) && ms < 100);
		printf("launch during %s face %d drained in %.2f ms\n", files[i], face, ms);
		covers_paused = false;
	}
	pending_drop = NULL;
	/* A shortcut's icon holds the library: the lanes stay paused and its own reads still finish. */
	{
		cover_t kept = {.data = covers_buf_alloc(), .w = 8, .h = 8}, read = {0};
		assert(kept.data);
		memset(kept.data, 0x5a, COVER_PACK_BYTES);
		write_cv2("kept.cv2", &kept);
		covers_paused = true;
		int sw, sh;
		assert(!box_scan("scan.jpg", SPINE_LOGO_W, &sw, &sh, NULL));
		library_changes++;
		u32 *side = box_scan("scan.jpg", SPINE_LOGO_W, &sw, &sh, NULL);
		assert(side && (sw == SPINE_LOGO_W || sh == SPINE_LOGO_W));
		assert(read_cv2("kept.cv2", &read) && read.w == 8 && !memcmp(read.data, kept.data, COVER_PACK_BYTES));
		library_changes--;
		assert(covers_lane_read_stopped());
		covers_paused = false;
		free(side);
		covers_buf_free(read.data);
		covers_buf_free(kept.data);
		remove("kept.cv2");
		puts("a held library reads its own pictures while the lanes are paused");
	}
	pthread_t jobs[3];
	for (int i = 0; i < 3; i++) assert(!pthread_create(&jobs[i], NULL, scan_face, sizes+i));
	for (int i = 0; i < 3; i++) {
		assert(!pthread_join(jobs[i], NULL));
		char cache[PATH_LEN];
		snprintf(cache, sizeof(cache), BBP_SCAN_FMT, (unsigned long long)own_png_hash_ci("scan.jpg"), sizes[i]);
		assert(access(cache, F_OK) == 0);
	}
	int w,h,stop = 0;
	for (int max = 64; max <= 256; max *= 2) {
		const char *source = "base-big.jpg";
		u32 *first = box_scan(source,max,&w,&h,&stop);
		assert(first && w == max && h == max);
		char cache[PATH_LEN];
		snprintf(cache, sizeof(cache), BBP_SCAN_FMT, (unsigned long long)own_png_hash_ci(source), max);
		assert(access(cache, F_OK) == 0);
		u32 *again = box_scan(source,max,&w,&h,&stop);
		assert(again && !memcmp(first,again,w*h*sizeof(*first)));
		free(again);
		free(first);
	}
}

#include "shortcut.inc"

int main(int argc, char **argv)
{
	assert(argc == 4);
	const char *png_src = argv[1];
	const char *jpg_src = argv[2];
	const char *bmp_src = argv[3];

	mk_dir("sdmc:");
	mk_dir("sdmc:/3ds");
	mk_dir(BBP_ROOT);
	mk_dir(BBP_CONFIG_DIR);
	mk_dir(COVER_DIR);
	mk_dir(COVER_DIR "/gba");
	mk_dir(COVER_DIR "/gb");
	mk_dir(COVER_DIR "/nes");
	mk_dir(COVER_DIR "/ps1");
	mk_dir(COVER_DIR "/snes");
	mk_dir(COVER_DIR "/nds");
	mk_dir(BBP_CACHE_DIR);
	mk_dir(BBP_COVER_CACHE_DIR);
	mk_dir("roms");
	mk_dir("roms/gba");
	mk_dir("roms/gba/covers");
	mk_dir("roms/ps1");
	mk_dir("roms/ps1/covers");
	mk_dir("roms/nes");
	mk_dir("roms/gb");
	mk_dir("roms/snes");
	mk_dir("roms/nds");

	covers_core = calloc(1, sizeof(*covers_core));
	assert(covers_core);
	covers_core->slot_count = 4;
	covers_core->pool_buffers = 2;
	covers_core->pool_used = calloc(2, 1);

	launch_scans();
	shortcut_check(png_src, bmp_src);
	const char *game = "roms/gba/Atlas.gba";
	char found[PATH_LEN];
	copy_f(png_src, "roms/gba/covers/Atlas.spine.png");
	copy_f(jpg_src, "roms/gba/Atlas.spine.JPG");
	copy_f(bmp_src, "roms/gba/Atlas.back.bmp");
	touch_file("roms/gba/Atlas.side.png", "reserved");
	assert(box_face_find(game, BOX_SPINE, found, sizeof(found)));
	assert(!strcmp(found, "roms/gba/Atlas.spine.JPG"));
	assert(box_face_find(game, BOX_BACK, found, sizeof(found)));
	assert(!strcmp(found, "roms/gba/Atlas.back.bmp"));
	assert(!own_png_path("gba/Atlas", game, found, sizeof(found)));
	box_files choices = {0};
	box_local_files(game, BOX_SPINE, &choices);
	assert(choices.count == 2);
	assert(!strcmp(choices.files[0], "roms/gba/Atlas.spine.JPG"));
	assert(!strcmp(choices.files[1], "roms/gba/covers/Atlas.spine.png"));
	assert(box_face_save(game, BOX_FRONT, png_src));
	assert(box_face_save(game, BOX_SPINE, ""));
	assert(box_face_save(game, BOX_BACK, jpg_src));
	own_pngs_scan();
	assert(!box_face_choice(game, BOX_SPINE, found, sizeof(found)));
	assert(box_face_find(game, BOX_SPINE, found, sizeof(found)));
	assert(!strcmp(found, "roms/gba/Atlas.spine.JPG"));
	assert(box_face_find(game, BOX_BACK, found, sizeof(found)) && !strcmp(found, jpg_src));
	assert(own_png_path("gba/Renamed", game, found, sizeof(found)) && !strcmp(found, png_src));
	assert(!box_face_find("roms/gb/Atlas.gb", BOX_FRONT, found, sizeof(found)));
	assert(box_face_save(game, BOX_BACK, "gone.png"));
	assert(!box_face_choice(game, BOX_BACK, found, sizeof(found)));
	assert(box_face_find(game, BOX_BACK, found, sizeof(found)));
	assert(!strcmp(found, "roms/gba/Atlas.back.bmp"));
	assert(!box_face_save(game, BOX_FRONT, "bad\npath"));
	assert(!box_face_find(game, (enum box_face)3, found, sizeof(found)));

	/* 1. Format priority in same directory: .png > .jpg > .jpeg > .bmp (case-insensitive) */
	touch_file("roms/gba/Hack.BMP", "b");
	touch_file("roms/gba/Hack.JPEG", "j2");
	touch_file("roms/gba/Hack.JPG", "j1");
	touch_file("roms/gba/Hack.PNG", "p");
	own_pngs_scan();
	char own[PATH_LEN];
	assert(own_png_path("gba/Hack", "roms/gba/Hack.gba", own, sizeof(own)));
	assert(!strcmp(own, "roms/gba/Hack.PNG"));

	remove("roms/gba/Hack.PNG");
	own_pngs_scan();
	assert(own_png_path("gba/Hack", "roms/gba/Hack.gba", own, sizeof(own)));
	assert(!strcmp(own, "roms/gba/Hack.JPG"));

	remove("roms/gba/Hack.JPG");
	own_pngs_scan();
	assert(own_png_path("gba/Hack", "roms/gba/Hack.gba", own, sizeof(own)));
	assert(!strcmp(own, "roms/gba/Hack.JPEG"));

	remove("roms/gba/Hack.JPEG");
	own_pngs_scan();
	assert(own_png_path("gba/Hack", "roms/gba/Hack.gba", own, sizeof(own)));
	assert(!strcmp(own, "roms/gba/Hack.BMP"));
	remove("roms/gba/Hack.BMP");

	/* 2. Location priority: <rom_dir> > <rom_dir>/covers > COVER_DIR/<sys> */
	touch_file(COVER_DIR "/gba/Loc.png", "global");
	touch_file("roms/gba/covers/Loc.bmp", "sub");
	touch_file("roms/gba/Loc.jpg", "next");
	own_pngs_scan();
	assert(own_png_path("gba/Loc", "roms/gba/Loc.gba", own, sizeof(own)));
	assert(!strcmp(own, "roms/gba/Loc.jpg"));

	remove("roms/gba/Loc.jpg");
	own_pngs_scan();
	assert(own_png_path("gba/Loc", "roms/gba/Loc.gba", own, sizeof(own)));
	assert(!strcmp(own, "roms/gba/covers/Loc.bmp"));

	remove("roms/gba/covers/Loc.bmp");
	own_pngs_scan();
	assert(own_png_path("gba/Loc", "roms/gba/Loc.gba", own, sizeof(own)));
	assert(!strcmp(own, COVER_DIR "/gba/Loc.png"));
	remove(COVER_DIR "/gba/Loc.png");

	/* 3. PS1: adjacent ROM, covers/, COVER_DIR/, COVER_DIR/ps1/, and .m3u vs disc 1 key */
	touch_file("roms/ps1/FF7.m3u", "FF7 (Disc 1).chd\n");
	touch_file("roms/ps1/FF7 (Disc 1).jpg", "disc1");
	own_pngs_scan();
	assert(own_png_path("FF7 (Disc 1)", "roms/ps1/FF7.m3u", own, sizeof(own)));
	assert(!strcmp(own, "roms/ps1/FF7 (Disc 1).jpg"));

	touch_file("roms/ps1/FF7.bmp", "m3u");
	own_pngs_scan();
	assert(own_png_path("FF7 (Disc 1)", "roms/ps1/FF7.m3u", own, sizeof(own)));
	assert(!strcmp(own, "roms/ps1/FF7.bmp"));
	remove("roms/ps1/FF7.bmp");
	remove("roms/ps1/FF7 (Disc 1).jpg");

	touch_file(COVER_DIR "/ps1/Multi.JPG", "ps1dir");
	own_pngs_scan();
	assert(!own_png_path("Multi (Disc 1)", "roms/ps1/Multi (Disc 1).chd", own, sizeof(own)));
	assert(own_png_path("Multi", "roms/ps1/Multi.chd", own, sizeof(own)));
	assert(!strcmp(own, COVER_DIR "/ps1/Multi.JPG"));
	remove(COVER_DIR "/ps1/Multi.JPG");

	touch_file(COVER_DIR "/Legacy.bmp", "legacy");
	own_pngs_scan();
	assert(own_png_path("Legacy", "roms/ps1/Legacy.chd", own, sizeof(own)));
	assert(!strcmp(own, COVER_DIR "/Legacy.bmp"));
	remove(COVER_DIR "/Legacy.bmp");

	/* 4. GB/GBC multi-DB, NES, SNES, NDS */
	touch_file(COVER_DIR "/gb/Pocket.jpg", "gb");
	touch_file(COVER_DIR "/nes/MarioHack.BMP", "nes");
	touch_file(COVER_DIR "/snes/Kaizo.jpeg", "snes");
	touch_file(COVER_DIR "/nds/Romhack.JPG", "nds");
	own_pngs_scan();
	assert(own_png_maybe("gb/0/Pocket") && own_png_maybe("gb/1/Pocket"));
	assert(own_png_path("gb/0/Pocket", "roms/gb/Pocket.gb", own, sizeof(own)) && !strcmp(own, COVER_DIR "/gb/Pocket.jpg"));
	assert(own_png_path("gb/1/Pocket", "roms/gb/Pocket.gbc", own, sizeof(own)) && !strcmp(own, COVER_DIR "/gb/Pocket.jpg"));
	assert(own_png_path("nes/MarioHack", "roms/nes/MarioHack.nes", own, sizeof(own)) && !strcmp(own, COVER_DIR "/nes/MarioHack.BMP"));
	assert(own_png_path("snes/Kaizo", "roms/snes/Kaizo.sfc", own, sizeof(own)) && !strcmp(own, COVER_DIR "/snes/Kaizo.jpeg"));
	assert(own_png_path("nds/Romhack", "roms/nds/Romhack.nds", own, sizeof(own)) && !strcmp(own, COVER_DIR "/nds/Romhack.JPG"));

	/* 5. End-to-end cache invalidation through covers_worker_load_cover:
	 *    load .jpg -> switch to .bmp -> switch to .png -> delete -> clears .cv2 & user mark. */
	game_t g = { .title = "Switch", .cover_key = "gba/Switch", .discs = { "roms/gba/Switch.gba" }, .ndiscs = 1 };
	cover_t c = {0};
	bool retry = true, fresh = false;
	char cv2[PATH_LEN];
	covers_cache_path(g.cover_key, ".cv2", cv2, sizeof(cv2));
	struct stat st;

	copy_f(jpg_src, "roms/gba/Switch.jpg");
	own_pngs_scan();
	assert(covers_worker_load_cover(NULL, &g, &retry, false, true, &c, &fresh));
	assert(fresh && !stat(cv2, &st));
	long sz1 = 0, mt1 = 0;
	assert(boxart_user_get(g.cover_key, &sz1, &mt1));
	covers_buf_free(c.data); c = (cover_t){0}; fresh = false;

	/* Cached hit without changes */
	assert(covers_worker_load_cover(NULL, &g, &retry, false, true, &c, &fresh));
	assert(!fresh);
	covers_buf_free(c.data); c = (cover_t){0};

	/* Switch to .bmp (remove .jpg, add .bmp) */
	remove("roms/gba/Switch.jpg");
	copy_f(bmp_src, "roms/gba/Switch.bmp");
	own_pngs_scan();
	assert(covers_worker_load_cover(NULL, &g, &retry, false, true, &c, &fresh));
	assert(fresh);
	covers_buf_free(c.data); c = (cover_t){0}; fresh = false;

	/* Add higher-priority .png alongside .bmp */
	copy_f(png_src, "roms/gba/Switch.png");
	own_pngs_scan();
	assert(covers_worker_load_cover(NULL, &g, &retry, false, true, &c, &fresh));
	assert(fresh);
	covers_buf_free(c.data); c = (cover_t){0}; fresh = false;

	/* Remove both -> cache file and user mark cleared */
	remove("roms/gba/Switch.png");
	remove("roms/gba/Switch.bmp");
	own_pngs_scan();
	assert(!covers_worker_load_cover(NULL, &g, &retry, false, true, &c, &fresh));
	assert(stat(cv2, &st) != 0);
	assert(!boxart_user_get(g.cover_key, &sz1, &mt1));

	free(covers_core->pool);
	free(covers_core->pool_used);
	covers_lock();
	own_png_dirs_clear_locked();
	free(covers_own_pngs);
	LightLock_Unlock(&covers_list_lock);
	free(covers_core);
	puts("PASS custom boxart discovery, priority, multi-system, and cache invalidation");
	return 0;
}
