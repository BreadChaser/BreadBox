/* A first Play makes the game's save folder behind the loading card on every cartridge system: the launch hands the
 * folder to the launch wait (bbm_publish_empty_wait, a worker), and the menu thread creates no folder. Runs the real
 * NES route and the real Game Boy adapter on a host card and counts their card calls per thread.
 * GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include <zlib.h>
#include <minizip/zip.h>
#include "bb_system.h"
#include "gb_cart.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "nes_progress.h"
#include "bb_first_folder.h"
#include "safefile.h"
#include "gba_save_scan.h"
#include "gb_bridge.h"
#include "tree_util.h"

typedef struct { unsigned dirs, renames, creates, calls; } counts;
static counts on_menu, on_worker;
static pthread_t menu_thread;
static unsigned publisher_calls, fast_calls;
static bool started_without_folder, paths_while_pending;
static unsigned menu_dirs_at_start;
static int failures;
static bool cancel_next;
static bool force_wait, discard_next;             /* the publisher skips the fast path (a first folder it does not cover) */
static const char *fail_list;       /* a listing of a path ending like this fails with an I/O error */
extern bool bbp_host_launch_moves;
uint32_t bbp_session_lease(void);
void bbp_session_saves_done(void);            /* the player leaves the wait: the worker still finishes, the launch is declined */
static int fail_new_dir = -1;       /* the worker's next N-th new folder fails with a full card (0: the next one) */

static counts *here(void) { return pthread_equal(pthread_self(), menu_thread) ? &on_menu : &on_worker; }
static void reset(void)
{
	memset(&on_menu, 0, sizeof on_menu);
	memset(&on_worker, 0, sizeof on_worker);
	publisher_calls = fast_calls = 0;
}

extern int __real_mkdir(const char *, mode_t);
extern int __real_rename(const char *, const char *);
extern int __real_renameat2(int, const char *, int, const char *, unsigned);
extern int __real_open(const char *, int, ...);
extern FILE *__real_fopen(const char *, const char *);
extern int __real_stat(const char *, struct stat *);
extern DIR *__real_opendir(const char *);

int __wrap_mkdir(const char *p, mode_t m)
{
	struct stat st;
	if (fail_new_dir >= 0 && !pthread_equal(pthread_self(), menu_thread) && __real_stat(p, &st) && fail_new_dir-- == 0) {
		here()->calls++;
		errno = ENOSPC;
		return -1;
	}
	int r = __real_mkdir(p, m);
	counts *c = here();
	c->calls++;
	if (!r) c->dirs++;
	return r;
}
int __wrap_rename(const char *a, const char *b) { here()->calls++; here()->renames++; return __real_rename(a, b); }
int __wrap_renameat2(int a, const char *p, int b, const char *q, unsigned f)
{
	here()->calls++;
	here()->renames++;
	return __real_renameat2(a, p, b, q, f);
}
int __wrap_open(const char *p, int f, ...)
{
	va_list a;
	va_start(a, f);
	unsigned m = va_arg(a, unsigned);
	va_end(a);
	here()->calls++;
	if (f & O_CREAT) here()->creates++;
	return __real_open(p, f, m);
}
bool gb_bridge_loaded_start(const char *, unsigned);
static const char *tracked;
static unsigned opens;
FILE *__wrap_fopen(const char *p, const char *m)
{
	if (tracked && !strcmp(tracked, p)) opens++;
	here()->calls++;
	if (m[0] != 'r') here()->creates++;
	return __real_fopen(p, m);
}
int __wrap_stat(const char *p, struct stat *s) { here()->calls++; return __real_stat(p, s); }
DIR *__wrap_opendir(const char *p)
{
	here()->calls++;
	size_t n = strlen(p), f = fail_list ? strlen(fail_list) : 0;
	if (fail_list && n >= f && !strcmp(p + n - f, fail_list)) {
		errno = EIO;
		return NULL;
	}
	return __real_opendir(p);
}

/* The app's launch publisher (platform/3ds/bb_launch_wait.c), modeled: a game with nothing earlier gets its folder from
 * the save worker after the game has started (bb_first_folder.c); any other first folder is made while the loading
 * card waits. The test holds the worker until it releases it, so it can look at the card while the game "runs". */
static pthread_t worker_thread;
static bool worker_live, worker_hold;
static pthread_mutex_t hold_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hold_cond = PTHREAD_COND_INITIALIZER;
static void *first_folder_worker(void *job)
{
	pthread_mutex_lock(&hold_lock);
	while (worker_hold) pthread_cond_wait(&hold_cond, &hold_lock);
	pthread_mutex_unlock(&hold_lock);
	bbp_first_folder_run(job);
	return NULL;
}
static void release_worker(void)
{
	pthread_mutex_lock(&hold_lock);
	worker_hold = false;
	pthread_cond_broadcast(&hold_cond);
	pthread_mutex_unlock(&hold_lock);
	if (worker_live) pthread_join(worker_thread, NULL);
	worker_live = false;
}
/* The session's lease stays while the save worker still has the folder (bb_save_background_idle on the console). */
bool bb_save_background_idle(void) { return !worker_live; }
typedef struct { char *out; size_t cap; const bbp_folder_owner *owner; bool ok; } job;
static void *publish(void *arg)
{
	job *j = arg;
	j->ok = bbp_publish_game_folder(j->out, j->cap, j->owner);
	return NULL;
}
int bbm_publish_empty_wait(char *out, size_t cap, const bbp_folder_owner *owner)
{
	publisher_calls++;
	bbp_first_folder *first = force_wait ? NULL : bbp_first_folder_prepare(out, cap, owner);
	if (first && discard_next) {   /* the console's publisher when its writer slot is refused: back to the wait */
		discard_next = false;
		bbp_first_folder_discard(first);
		first = NULL;
		if (cap) out[0] = 0;
	}
	if (first) {
		fast_calls++;
		worker_live = !pthread_create(&worker_thread, NULL, first_folder_worker, first);
		return worker_live ? 1 : 0;
	}
	job j = {out, cap, owner, false};
	pthread_t worker;
	if (pthread_create(&worker, NULL, publish, &j) || pthread_join(worker, NULL)) return 0;
	if (cancel_next) {
		cancel_next = false;
		return -1;
	}
	return j.ok;
}

void log_printf(const char *fmt, ...) { (void)fmt; }
void sweep_fill_owner_hex16(const void *rec, size_t len, char out[17])
{
	snprintf(out, 17, "%08x%08x", (unsigned)crc32(0, rec, (uInt)len), (unsigned)len);
}

static struct { char path[700]; bool done, ok; } early;
static void *early_writer(void *unused)
{
	(void)unused;
	static const unsigned char sram[8192] = {7};
	safe_format_t fmt = {.size = sizeof sram};
	early.ok = safe_write(early.path, &fmt, sram, false);
	__atomic_store_n(&early.done, true, __ATOMIC_RELEASE);
	return NULL;
}

static bool has_owner(const char *folder)
{
	char id[600];
	struct stat st;
	snprintf(id, sizeof id, "%s/game.id", folder);
	return folder[0] && !__real_stat(id, &st);
}

static void expect(bool ok, const char *what)
{
	if (ok) return;
	fprintf(stderr, "first-start: FAIL %s\n", what);
	failures++;
}

static void nes_game(unsigned n, bb_content_id *cart, bb_content_id *legacy, bb_nes_owner *owner)
{
	memset(cart, 0, sizeof *cart);
	memset(legacy, 0, sizeof *legacy);
	memset(owner, 0, sizeof *owner);
	cart->crc = 0xD445F690u + n;
	snprintf(cart->key, sizeof cart->key, "NES-CART-%08X", (unsigned)cart->crc);
	legacy->crc = 0x3337EC40u + n;
	snprintf(legacy->key, sizeof legacy->key, "NES-%08X", (unsigned)legacy->crc);
	memcpy(owner->magic, BB_NES_OWNER_MAGIC, sizeof owner->magic);
	for (unsigned i = 0; i < sizeof owner->digest; i++) owner->digest[i] = (unsigned char)(i * 7 + n * 13 + 3);
	owner->crc = (uint32_t)crc32(0, owner->digest, sizeof owner->digest);
}

static bbp_route_result nes_start(unsigned n, const char *title, bool batch, char folder[512])
{
	bb_content_id cart, legacy;
	bb_nes_owner owner;
	nes_game(n, &cart, &legacy, &owner);
	reset();
	worker_hold = true;
	bbp_route_result r = bb_nes_progress_route_as(folder, &cart, &legacy, NULL, title, &owner, true, batch);
	/* the game is running now: the folder may not exist yet, and nothing was made on the menu thread */
	struct stat st;
	started_without_folder = worker_live && r == BBP_ROUTE_NEW && __real_stat(folder, &st) && errno == ENOENT;
	if (started_without_folder) {   /* the session builds its save paths now, before the folder records its save name */
		bbp_game g = {.system = "nes", .key = cart.key, .progress_dir = folder};
		char path[700], want[300];
		snprintf(want, sizeof want, "/%s.sav", title);
		paths_while_pending = bbp_path(path, sizeof path, BBP_BATTERY, &g, 0, NULL) > 0 &&
			strlen(path) > strlen(want) && !strcmp(path + strlen(path) - strlen(want), want);
	}
	if (started_without_folder) {
		bbp_game g = {.system = "nes", .key = cart.key, .progress_dir = folder};
		char base[700], battery[700];
		expect(bbp_path(base, sizeof base, BBP_STATE_BASE, &g, 0, NULL) > 0 &&
		       bbp_path(battery, sizeof battery, BBP_BATTERY, &g, 0, NULL) > 0 &&
		       bbp_empty_first_slot(base, battery), "unpublished first slot is empty");
		expect(!bbp_empty_first_slot(folder, battery) && !bbp_empty_first_slot(base, folder), "no other path can bypass recovery");
	}
	menu_dirs_at_start = on_menu.dirs;
	release_worker();
	bbp_session_end();
	return r;
}

static void report(const char *what)
{
	printf("first-start: %-26s publisher %u | menu thread: %u calls, %u new folders, %u renames, %u new files"
	       " | worker: %u calls, %u new folders, %u renames, %u new files\n", what, publisher_calls,
	       on_menu.calls, on_menu.dirs, on_menu.renames, on_menu.creates,
	       on_worker.calls, on_worker.dirs, on_worker.renames, on_worker.creates);
}

static void check_gb_archive(const char *rom, const char *key)
{
 const char *path="sdmc:/roms/gb/Catrap (USA).zip";
 unsigned char image[32768], header[0x150];
 FILE *file=fopen(rom,"rb");
 expect(file && fread(image,1,sizeof image,file)==sizeof image,"read the plain cartridge");
 if(!file)return;
 fclose(file);
 char folders[3][512]={{0}}, battery[700];
 for(int copy=0;copy<3;copy++){
  if(copy){
   if(copy==2)image[777]^=1; /* outside the sampled windows, same title and header */
   zipFile z=zipOpen(path,APPEND_STATUS_CREATE);
   expect(z && zipOpenNewFileInZip(z,"Games/Catrap [USA].gb",NULL,NULL,0,NULL,0,NULL,Z_DEFLATED,6)==ZIP_OK &&
          zipWriteInFileInZip(z,image,sizeof image)==ZIP_OK && zipCloseFileInZip(z)==ZIP_OK &&
          zipClose(z,NULL)==ZIP_OK,"make a ZIP cartridge");
   expect(gb_bridge_slot_header(path,header) && !memcmp(header,image,sizeof header),
          "Save Slots reads the actual member header");
   bb_content_id id={0};
   expect(bb_gb_identify(path,NULL,&id,NULL,0),"shortcut identity accepts a ZIP path");
  }
  reset();
  worker_hold=true;
  expect(gb_bridge_launch_folder(copy?path:rom,folders[copy])==0,"resolve the cartridge's progress folder");
  release_worker();
  bbp_session_end();
  expect(has_owner(folders[copy]),"folder has an owner");
  if(!copy){
   bbp_game g={.system="gb",.key=key,.progress_dir=folders[0]};
   expect(bbp_path(battery,sizeof battery,BBP_BATTERY,&g,0,NULL)>0 &&
          tree_write_file(battery,"save",4,false),"seed player battery");
  }else{
   expect((strcmp(folders[0],folders[copy])==0)==(copy==1),"only identical bytes share the existing folder");
   expect(safe_verify(battery,"save",4),"original battery remains in place and unchanged");
   expect(gb_bridge_settings_route(path),"ZIP settings route");
  }
 }
}

int main(void)
{
	char base[] = "first-start.XXXXXX";
	if (!mkdtemp(base) || chdir(base)) { perror("first-start"); return 1; }
	menu_thread = pthread_self();
	/* A card after Setup moved some saves: its saves root, Backups and receipt; the boot fence ran at startup. */
	if (!tree_mkdir_p(BBP_SAVES_DIR) || !tree_mkdir_p(BBP_PROGRESS_BACKUPS_DIR) ||
	    !tree_mkdir_p(BBP_OLD_SAVES("nes")) || !tree_mkdir_p(BBP_OLD_STATES("nes")) ||
	    !tree_write_file(BBP_SETUP_MOVE_RECEIPT, "1", 1, false) || !bbg_boot(BB_PROGRESS_ROOT)) {
		fprintf(stderr, "first-start: card setup failed\n");
		return 1;
	}
	char folder[512];

	expect(nes_start(1, "Super Mario Bros. (World)", false, folder) == BBP_ROUTE_NEW, "NES first start made no folder");
	report("NES first game");
	expect(fast_calls == 1 && started_without_folder && menu_dirs_at_start == 0,
	       "a never-played NES game must start before its folder exists");
	expect(paths_while_pending, "the game's battery path must resolve while its folder is still being made");
	expect(on_menu.dirs == 0 && on_menu.creates == 0, "NES first start created a folder or file on the menu thread");
	expect(on_worker.dirs == 6, "NES first game: system folder, backup group, Whole, Set aside, build, Slot 1");
	expect(has_owner(folder) && bbp_first_folder_last() == 1, "the worker must finish the folder the game was told");

	expect(nes_start(1, "Super Mario Bros. (World)", false, folder) == BBP_ROUTE_NEW, "NES repeat start lost its folder");
	report("NES repeat start");
	expect(publisher_calls == 0 && on_menu.dirs + on_worker.dirs == 0 && on_menu.renames == 0,
	       "NES repeat start wrote to the card");

	expect(nes_start(2, "Contra (USA)", false, folder) == BBP_ROUTE_NEW, "second NES game made no folder");
	report("NES second new game");
	expect(fast_calls == 1 && started_without_folder && on_menu.dirs == 0 && on_worker.dirs == 5,
	       "a later new NES game must also start at once and get its five folders from the worker");

	expect(nes_start(3, "Gradius (USA)", true, folder) == BBP_ROUTE_NEW, "Setup's batch made no folder");
	report("NES Setup batch");
	expect(publisher_calls == 0, "Setup's batch has no loading card: it must publish on its own worker");

	/* Earlier progress (an old flat battery): never the fast path. The console's launch never moves (Setup's batch
	 * does): it plays the old layout and makes no folder. */
	bbp_host_launch_moves = false;
	bb_content_id cart, legacy;
	bb_nes_owner own;
	nes_game(30, &cart, &legacy, &own);
	char battery[256];
	snprintf(battery, sizeof battery, "%s/%s.sav", BBP_OLD_SAVES("nes"), cart.key);
	unsigned char sram[8192] = {1};
	expect(tree_write_file(battery, sram, sizeof sram, false), "old battery");
	expect(nes_start(30, "Old Save Quest", false, folder) == BBP_ROUTE_LEGACY && publisher_calls == 0 &&
	       on_menu.dirs + on_worker.dirs == 0, "a game with earlier progress must keep the old layout, never the fast path");
	report("NES with earlier progress");

	/* A check that cannot read the old layout: the launch stops before any publisher. */
	fail_list = "saves/nes";
	bbp_route_result unreadable = nes_start(31, "Unreadable Quest", false, folder);
	fail_list = NULL;
	expect(unreadable != BBP_ROUTE_NEW && publisher_calls == 0 && on_menu.dirs + on_worker.dirs == 0,
	       "an unreadable old layout must never take the fast path");
	report("NES unreadable old layout");
	bbp_host_launch_moves = true;

	/* A save written while the folder is still being made (the battery writer, the Quit's Continue point) waits for
	 * it, then lands in the finished folder. */
	nes_game(33, &cart, &legacy, &own);
	reset();
	worker_hold = true;
	expect(bb_nes_progress_route_as(folder, &cart, &legacy, NULL, "Early Save", &own, true, false) == BBP_ROUTE_NEW &&
	       worker_live, "early-save game start");
	snprintf(early.path, sizeof early.path, "%s/Slot 1/Early Save.sav", folder);
	pthread_t writer;
	expect(!pthread_create(&writer, NULL, early_writer, NULL), "writer thread");
	struct timespec wait = {.tv_nsec = 200000000};
	nanosleep(&wait, NULL);
	expect(!__atomic_load_n(&early.done, __ATOMIC_ACQUIRE), "a save into the pending folder must wait for it");
	release_worker();
	pthread_join(writer, NULL);
	expect(early.ok && has_owner(folder), "the waiting save must land in the finished folder");
	bbp_session_end();
	report("NES save before the folder");

	/* Quit before the worker finished: the game's reservation stays until the folder is done. */
	nes_game(32, &cart, &legacy, &own);
	reset();
	worker_hold = true;
	expect(bb_nes_progress_route_as(folder, &cart, &legacy, NULL, "Quick Quit", &own, true, false) == BBP_ROUTE_NEW,
	       "quick-quit game start");
	bbp_session_end();
	expect(bbp_session_lease() != 0, "the reservation must outlive a Quit while the folder is being made");
	release_worker();
	bbp_session_saves_done();
	expect(bbp_session_lease() == 0 && has_owner(folder), "the reservation ends once the folder is done");
	report("NES Quit before the folder");

	/* A prepared fast start given back (the console's writer slot refused): nothing pending, the wait makes the folder,
	 * and the path builder asks the folder's own record. */
	discard_next = true;
	expect(nes_start(34, "Given Back", false, folder) == BBP_ROUTE_NEW && fast_calls == 0 && has_owner(folder) &&
	       bbp_first_folder_pending() == 0, "a discarded fast start must fall back to the wait and leave nothing pending");
	report("NES discarded fast start");

	/* GBA's launch listing (gba_save_scan.c) answers the old-layout record reads that ask it (the launch's loader,
	 * the old ROM-owner record): a name it lists as missing is absent without asking the card; a listed name is never
	 * absent. Every other name check (a write's stage, a park, a recovery) asks the card, listing or not. */
	expect(tree_mkdir_p("sdmc:/3ds/BreadBox/saves/gba") &&
	       tree_write_file("sdmc:/3ds/BreadBox/saves/gba/0123456789abcdef.rom-owner", "x", 1, false), "old GBA record");
	gba_save_scan_begin();
	safe_startup_probe(gba_save_scan_absent);
	reset();
	const safe_format_t one_byte = {.size = 1};
	safe_info_t info;
	bool listed = gba_save_scan_absent("sdmc:/3ds/BreadBox/saves/gba/fedcba9876543210.rom-owner");   /* lists once */
	unsigned before = on_menu.calls;
	expect(listed && !safe_startup_load("sdmc:/3ds/BreadBox/saves/gba/fedcba9876543210.rom-owner", &one_byte, &info) &&
	       info.outcome == SAFE_ABSENT && on_menu.calls == before, "a listed-missing record must not ask the card");
	expect(safe_name("sdmc:/3ds/BreadBox/saves/gba/fedcba9876543210.rom-owner.tmp", NULL) == SAFE_NAME_ABSENT &&
	       on_menu.calls > before, "a name check asks the card while the listing is on");
	void *got = safe_startup_load("sdmc:/3ds/BreadBox/saves/gba/0123456789abcdef.rom-owner", &one_byte, &info);
	expect(got && info.outcome == SAFE_LOADED && !gba_save_scan_absent("sdmc:/3ds/BreadBox/saves/gba/0123456789abcdef.rom-owner"),
	       "a listed record is read from the card");
	safe_release(got);
	safe_startup_probe(NULL);
	gba_save_scan_end();
	report("GBA listing answers record reads");

	/* The wait (a first folder this fast path does not take): Cancel finishes the folder and declines the launch;
	 * the next Play finds it. */
	force_wait = true;
	cancel_next = true;
	expect(nes_start(4, "Cancel Quest", false, folder) == BBP_ROUTE_BLOCKED && bbp_route_declined() && !folder[0],
	       "Cancel must decline the launch with no folder path");
	report("NES wait, Cancel");
	expect(nes_start(4, "Cancel Quest", false, folder) == BBP_ROUTE_NEW && publisher_calls == 0 &&
	       on_menu.dirs + on_worker.dirs == 0, "the next Play after Cancel must find the finished folder");
	force_wait = false;

	/* A full card at each new folder, on the wait and on the fast path. Wait: the launch is refused. Fast: the game is
	 * already running, the folder is not made, nothing is left under its name, and the next Play completes it. */
	for (int mode = 0; mode < 2; mode++) {
		force_wait = mode == 0;
		for (int k = 0; k < 6; k++) {
			char title[32];
			snprintf(title, sizeof title, "Full Card %d %d", mode, k);
			unsigned n = 10 + (unsigned)(mode * 6 + k);
			fail_new_dir = k;
			bbp_route_result r = nes_start(n, title, false, folder);
			bool failed_here = fail_new_dir < 0;   /* the injected failure was reached */
			fail_new_dir = -1;
			if (failed_here && mode == 0)
				expect(r == BBP_ROUTE_BLOCKED && !bbp_route_declined() && !folder[0],
				       "a failed folder step must refuse a waited launch, not decline it");
			if (failed_here && mode == 1) {
				expect(r == BBP_ROUTE_NEW && bbp_first_folder_last() == -1 && !has_owner(folder),
				       "a failed folder step behind a running game must leave no folder under its name");
				bbp_game g = {.system = "nes", .key = "NES-CART-00000000", .progress_dir = folder};
				char path[700];
				expect(bbp_path(path, sizeof path, BBP_BATTERY, &g, 0, NULL) < 0,
				       "after a failed folder job no save path may be built for the missing folder");
			}
			expect(nes_start(n, title, false, folder) == BBP_ROUTE_NEW && has_owner(folder),
			       "the next Play after a failed folder step must complete the folder");
		}
	}
	force_wait = false;
	/* A full card behind a running game, then room again: the session's next write into the folder (the battery, or
	 * "Try again") makes the folder first and lands in it (bb_first_folder.c's gate). */
	{
		bb_content_id cart, legacy;
		bb_nes_owner owner;
		nes_game(40, &cart, &legacy, &owner);
		reset();
		worker_hold = true;
		fail_new_dir = 0;
		bbp_route_result r = bb_nes_progress_route_as(folder, &cart, &legacy, NULL, "Retry Quest", &owner, true, false);
		bbp_game g = {.system = "nes", .key = cart.key, .progress_dir = folder};
		char path[700];
		bool built = bbp_path(path, sizeof path, BBP_BATTERY, &g, 0, NULL) > 0;   /* the session's, at its start */
		release_worker();
		fail_new_dir = -1;
		expect(r == BBP_ROUTE_NEW && built && bbp_first_folder_last() == -1 && !has_owner(folder),
		       "a failed folder job keeps the session's save path and makes no folder");
		const safe_format_t fmt = {.size = 4};
		expect(safe_write(path, &fmt, "save", true) && has_owner(folder) && safe_verify(path, "save", 4),
		       "the next write after a failed folder job must make the folder again and land in it");
		bbp_session_end();
	}
	/* A folder job that published under a fallback name (made != j->path) must NOT be kept for retry:
	 * retrying with the same lease would publish a duplicate owner folder and lock the game out. */
	{
		bb_content_id cart, legacy;
		bb_nes_owner owner;
		nes_game(41, &cart, &legacy, &owner);
		reset();
		worker_hold = true;
		bbp_route_result r = bb_nes_progress_route_as(folder, &cart, &legacy, NULL, "Fallback Name", &owner, true, false);
		bbp_game g = {.system = "nes", .key = cart.key, .progress_dir = folder};
		char path[700];
		bool built = bbp_path(path, sizeof path, BBP_BATTERY, &g, 0, NULL) > 0;
		expect(r == BBP_ROUTE_NEW && built && __real_mkdir(folder, 0755) == 0,
		       "setup: claim the planned folder name while the worker waits");
		release_worker();
		expect(bbp_first_folder_last() == -1,
		       "publishing under a fallback name must still mark the planned path as not made");
		const safe_format_t fmt = {.size = 4};
		(void)safe_write(path, &fmt, "save", true);
		bbp_session_end();
		expect(rmdir(folder) == 0, "cleanup blocking dir");
		char recovered[512] = "";
		bbp_route_result r2 = nes_start(41, "Fallback Name", false, recovered);
		expect(r2 == BBP_ROUTE_NEW && has_owner(recovered) && strcmp(recovered, folder) != 0,
		       "a fallback-name publish must not retry into duplicate owner folders on the next Play");
	}
	report("NES full-card cases");

	/* Game Boy: the real adapter's launch route (systems/gb/sys_gb.c) on a real cartridge image. */
	const char *rom = "sdmc:/roms/gb/Catrap (USA).gb";
	char full[32], sampled[32], hex[17];
	unsigned char rec[44];
	size_t rec_len = 0;
	expect(tree_mkdir_p("sdmc:/roms/gb") && gb_bridge_make_rom(rom, "CATRAP", 7, full, sampled, rec, &rec_len, hex),
	       "Game Boy cartridge");
	reset();
	worker_hold = true;
	tracked = rom;
	expect(!gb_bridge_loaded_start(rom, 2) && !publisher_calls && opens == 1, "refused slot stops before publication");
	reset();
	worker_hold = true;
	opens = 0;
	expect(gb_bridge_loaded_start(rom, 0) && opens == 1, "Game Boy first start uses just the core read");
	release_worker();
	bbp_session_end();
	report("Game Boy first game");
	expect(fast_calls == 1 && on_menu.dirs == 0 && on_menu.creates == 0 && on_worker.dirs == 6,
	       "a never-played Game Boy game must start at once and get its folders from the worker");
	reset();
	opens = 0;
	expect(gb_bridge_loaded_start(rom, 0) && opens == 1 && !publisher_calls, "repeat checks the existing owner without a reread");
	bbp_session_end();
	report("Game Boy repeat");
	tracked = NULL;
	check_gb_archive(rom,full);
	const char *rom2 = "sdmc:/roms/gb/Tetris (World).gb";
	expect(gb_bridge_make_rom(rom2, "TETRIS", 9, full, sampled, rec, &rec_len, hex), "second Game Boy cartridge");
	reset();
	gb_bridge_move_path(rom2);
	report("Game Boy Setup batch");
	expect(publisher_calls == 0, "Game Boy Setup batch has no loading card: it must publish on its own worker");

	if (failures) return 1;
	printf("first-start: PASS (a never-played game starts at once; its folder comes from the worker; earlier progress never takes that path)\n");
	return 0;
}
