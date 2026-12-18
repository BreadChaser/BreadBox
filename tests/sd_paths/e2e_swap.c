/* End to end through the production code only: the save service writes real files (a sealed battery, owner-stamped
 * states) in the 0.9.5 layout, the launch route moves the game, the save service plays in the folder, a 0.9.5
 * session changes the old files, the route asks, "Use older" installs that copy whole, the save service loads it
 * (seal, state owner and CRC checked), and Earlier saves puts the played copy back, which loads the same way. */
#include "../common/sd_mkdir.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_save.h"
#include "bb_state_disk.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

void log_printf(const char *fmt, ...) { (void)fmt; }
bool breadbox_import_busy(void) { return false; }
static const bb_system_t gba_sys_stub = {.id = "gba", .name = "Game Boy Advance"};
const bb_system_t *const bb_systems[] = {&gba_sys_stub};
const unsigned bb_system_count = 1;
const bb_system_t *bb_system_by_id(const char *id) { return id && !strcmp(id, "gba") ? &gba_sys_stub : NULL; }

enum { RAM = 8192, SLOT = 13 };
#define KEY "gb3-E2ESWAP111111111111"
static unsigned char ram[RAM], core[4096];
static size_t state_size(void) { return sizeof core; }
static bool state_save(void *d, size_t n, size_t *used) { memcpy(d, core, n); *used = n; return true; }
static bb_state_result state_load(const void *d, size_t n, bool k) { (void)k; memcpy(core, d, n); return BB_STATE_OK; }
static bool battery(void **p, size_t *n) { *p = ram; *n = RAM; return true; }
static bool owner(const char *key, unsigned char *digest) { memset(digest, key[0], BB_STATE_OWNER_BYTES); return true; }
static const bb_save_ops ops = {.state_size = state_size, .state_save = state_save, .state_load = state_load,
	.battery = battery, .state_magic = "BBGBAST1", .state_owner = owner};

static char folder[512];
static const char *in_folder(const char *key) { return strcmp(key, KEY) ? NULL : folder; }
static const char *nowhere(const char *key) { (void)key; return NULL; }
static bb_shell_ops shell = {.progress_folder = nowhere};
static const bb_system_t sys = {.id = "gba", .save = &ops, .shell = &shell};

static const bbp_game old = {.system = "gba", .key = KEY, .history_key = KEY};
static unsigned char rec[36];
static char owner_hex[65];
static bbp_cartridge_owner check;
static bbm_game move;
static bbp_folder_owner spec;
static bbp_legacy_result present(void *ctx) { (void)ctx; return BBP_LEGACY_PRESENT; }

static void mkpath(const char *path)
{
	char p[512];
	snprintf(p, sizeof p, "%s", path);
	for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; __real_mkdir(p, 0700); *s = '/'; }
}

/* One session through the save service; in the folder when `moved`, in the 0.9.5 layout otherwise. Optionally plays
 * (battery and the postcard to v), and reports what loaded. */
static void session(bool moved, int play, unsigned char *battery_was, unsigned char *postcard_was)
{
	char bat[512], base[512], error[160];
	bbp_path(bat, sizeof bat, BBP_BATTERY, &old, 0, NULL);
	bbp_path(base, sizeof base, BBP_STATE_BASE, &old, 0, NULL);
	mkpath(bat);
	mkpath(base);
	shell.progress_folder = moved ? in_folder : nowhere;
	const bb_save_config c = {.system = &sys, .key = KEY, .battery_path = bat, .state_base = base, .identity = 7,
		.content_bytes = 65536};
	memset(ram, 0xEE, RAM);
	assert(bb_save_begin(&c, error, sizeof error));
	if (battery_was) *battery_was = ram[0];
	if (postcard_was) {
		memset(core, 0, sizeof core);
		*postcard_was = bb_save_exists(SLOT) && bb_save_state(SLOT, false) ? core[0] : 0;
	}
	if (play >= 0) {
		memset(ram, play, RAM);
		assert(bb_save_flush());
		memset(core, play, sizeof core);
		assert(bb_save_state(SLOT, true));
	}
	assert(bb_save_end(false));
}

static int asked;
static bbm_legacy_choice ask_older(const bbm_legacy_choice_info *i, void *c) { (void)i; (void)c; asked++; return BBM_CHOICE_USE_OLDER; }
static void no_notice(bbm_notice w, void *c) { (void)w; (void)c; assert(!"no notice expected"); }
static int no_pick(const bbm_whole_backup *l, int n, bbm_pick_reason h, void *c) { (void)l; (void)n; (void)h; (void)c; return -1; }

int main(void)
{
	mkpath(BB_PROGRESS_ROOT "/x");
	for (unsigned i = 0; i < 32; i++) rec[i] = (unsigned char)(0x61 + i);
	uint32_t crc = (uint32_t)crc32(0, rec, 32);
	memcpy(rec + 32, &crc, 4);
	bbp_owner_hex(rec, owner_hex);
	check = (bbp_cartridge_owner){rec, 0};
	move = (bbm_game){.old = &old, .dest_history_key = owner_hex};
	spec = (bbp_folder_owner){.system_folder = "Game Boy Advance", .title = "Swap", .tag = "E2ES-11111111",
		.owner_record = rec, .owner_bytes = 36, .verify = bbp_verify_cartridge_owner, .context = &check, .move = &move};
	static const bbm_cards cards = {.ask = ask_older, .notice = no_notice, .pick_whole = no_pick};
	bbm_set_cards(&cards);
	unsigned char b, p;

	session(false, 0xA1, NULL, NULL);                      /* 0.9.5 plays */
	assert(bbp_route_game_folder(folder, sizeof folder, &spec, present, NULL, true) == BBP_ROUTE_NEW && !asked);
	bbp_session_end();                                     /* the session that launch kept ends (saves drained) */
	session(true, 0xB2, &b, &p);                           /* 0.9.6 loads the moved copy and plays on */
	assert(b == 0xA1 && p == 0xA1);
	session(false, 0xC3, &b, &p);                          /* 0.9.5 again, on its own files */
	assert(b == 0xA1 && p == 0xA1);
	char out[512];
	assert(bbp_route_game_folder(out, sizeof out, &spec, present, NULL, true) == BBP_ROUTE_NEW && asked == 1);
	bbp_session_end();
	session(true, -1, &b, &p);                             /* the older copy, whole, through the seal and owner checks */
	assert(b == 0xC3 && p == 0xC3);
	puts("e2e: Use older installs the 0.9.5 battery and postcard whole; the save service loads both");

	bbm_whole_backup list[4];
	int n = bbm_whole_backup_list(folder, &move, list, 4);
	assert(n == 1);
	assert(bbm_whole_backup_restore(folder, &move, list[0].path, false) == BBM_SYNC_UPDATED);
	session(true, -1, &b, &p);
	assert(b == 0xB2 && p == 0xB2);
	assert(bbp_route_game_folder(out, sizeof out, &spec, present, NULL, true) == BBP_ROUTE_NEW && asked == 1);
	puts("e2e: Earlier saves puts the played copy back whole; it loads; no question afterwards");
	bbm_set_cards(NULL);
	return 0;
}
