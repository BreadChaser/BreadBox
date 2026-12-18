/* The battery seal through the production save service (bb_save.c), in a moved game folder:
 * (a) no battery and no seal: a game that never saved starts empty, no question;
 * (b) a seal and no battery candidate anywhere: never a silent empty start; the damaged-save question comes (Back
 *     leaves everything as it was; without a question the game does not start);
 * (c) a seal, a current file it does not accept, an older one it does: the older one plays, and the player is told. */
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "../common/save_name.h"
#include "app_policy.h"
#include "bb_paths.h"
#include "bb_progress_files.h"
#include "bb_save.h"
#include "bb_state_disk.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <stddef.h>
#include <unistd.h>
#include <zlib.h>

enum { RAM = 8192 };
static unsigned char ram[RAM];
static size_t state_size(void) { return sizeof(unsigned); }
static bool state_save(void *data, size_t n, size_t *used) { memset(data, 0, n); *used = n; return true; }
static bb_state_result state_load(const void *d, size_t n, bool k) { (void)d; (void)n; (void)k; return BB_STATE_OK; }
static bool battery(void **p, size_t *n) { *p = ram; *n = RAM; return true; }
static const bb_save_ops ops = {.state_size = state_size, .state_save = state_save, .state_load = state_load,
	.battery = battery};
bool breadbox_import_busy(void) { return false; }
void log_printf(const char *fmt, ...) { (void)fmt; }

#if BB_PROGRESS_PATHS
/* The owner-state module is not linked here: the fixture folder records the name "Fixture" (bb_paths.h hook). */
bool bbp_recorded_save_name(const char *progress_dir, char *out, size_t cap)
{
	(void)progress_dir;
	return snprintf(out, cap, "Fixture") < (int)cap;
}
#endif
#define FOLDER BB_PROGRESS_ROOT "/Game Boy Advance/Seal fixture [SEAL]"
#define BATTERY bbt_save_of(FOLDER)   /* no generation here: the Battery.sav fallback */
static const char *route(const char *key) { return strcmp(key, "fixture") ? NULL : FOLDER; }
static const bb_shell_ops shell = {.progress_folder = route};
static const bb_system_t sys = {.id = "gba", .save = &ops, .shell = &shell};
static char notices[512];
static void on_notice(const char *s) { snprintf(notices + strlen(notices), sizeof notices - strlen(notices), "%s|", s); }
static int asked, answer, saw_backup = -1, saw_unproven = -1;
static int ask(const bb_save_damage *d) { asked++; saw_backup = d->backup; saw_unproven = d->unproven; return answer; }

#include <dirent.h>
/* Some ring backup on the card holds RAM bytes of v. */
static bool ring_holds_in(const char *dir, unsigned char v)
{
	DIR *d = opendir(dir);
	bool hit = false;
	for (struct dirent *e; d && !hit && (e = readdir(d));) {
		if (e->d_name[0] == '.') continue;
		char p[900];
		struct stat st;
		snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
		if (stat(p, &st)) continue;
		if (S_ISDIR(st.st_mode)) { hit = ring_holds_in(p, v); continue; }
		if (st.st_size != RAM) continue;
		unsigned char b[RAM];
		FILE *f = fopen(p, "rb");
		bool all = f && fread(b, 1, RAM, f) == RAM;
		if (f) fclose(f);
		for (unsigned i = 0; all && i < RAM; i++) all = b[i] == v;
		hit = all;
	}
	if (d) closedir(d);
	return hit;
}
static bool ring_holds(unsigned char v) { return ring_holds_in(BBP_ROOT "/Saves/Backups", v) || ring_holds_in(BBP_BACKUPS_DIR, v); }

static void write_seal_for(unsigned char v)
{
	unsigned char b[RAM];
	memset(b, v, RAM);
	bbp_battery_seal s;
	memset(&s, 0, sizeof s);
	memcpy(s.magic, BBP_BATTERY_SEAL_MAGIC, 8);
	uint64_t h = 14695981039346656037ull;
	for (size_t i = 0; i < RAM; i++) h = (h ^ b[i]) * 1099511628211ull;
	s.prev_size = s.next_size = RAM;
	s.prev_crc = s.next_crc = (uint32_t)crc32(0, b, RAM);
	s.prev_fnv = s.next_fnv = h;
	s.crc = (uint32_t)crc32(0, (const unsigned char *)&s, offsetof(bbp_battery_seal, crc));
	FILE *sf = fopen(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME, "wb");
	assert(sf && fwrite(&s, sizeof s, 1, sf) == 1 && !fclose(sf));
}

static bool begin(void)
{
	char error[160], bat[512], base[512];
	snprintf(bat, sizeof bat, "%s", BATTERY);
	snprintf(base, sizeof base, FOLDER "/Slot 1/Postcard");
	const bb_save_config c = {.system = &sys, .key = "fixture", .battery_path = bat, .state_base = base,
		.identity = 1, .content_bytes = 65536, .notice = on_notice};
	notices[0] = 0;
	memset(ram, 0xEE, RAM);                     /* the core's RAM before the load: "empty" is not this */
	return bb_save_begin(&c, error, sizeof error);
}

static void play(unsigned char v)
{
	memset(ram, v, RAM);
	assert(bb_save_flush());
}

static bool exists(const char *p) { return !access(p, F_OK); }
static void park(const char *p, const char *as) { if (exists(p)) assert(!rename(p, as)); }

int main(void)
{
	assert(!__real_mkdir("sdmc:", 0700) && !test_mkdir(BBP_PARENT_DIR, 0700) && !test_mkdir(BBP_ROOT, 0700));
	assert(!test_mkdir(BB_PROGRESS_ROOT, 0700) && !test_mkdir(BB_PROGRESS_ROOT "/Game Boy Advance", 0700));
	assert(!test_mkdir(FOLDER, 0700) && !test_mkdir(FOLDER "/Slot 1", 0700));
	bb_save_on_damage(ask);

	/* (a) never saved: no battery, no seal: starts empty, no question */
	asked = 0;
	assert(begin() && !asked);
	assert(!exists(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME));
	play(0x11);                                  /* first save: battery + seal */
	play(0x22);                                  /* second: the first becomes the backup, the seal knows both */
	assert(bb_save_end(false));
	assert(exists(BATTERY) && exists(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME));
	puts("battery seal (a): a game that never saved starts empty without a question");

	/* (c) the current file is not one the seal accepts (same size, other bytes); the older one is */
	FILE *f = fopen(BATTERY, "r+b");
	unsigned char junk[RAM];
	memset(junk, 0x5A, RAM);
	assert(f && fwrite(junk, 1, RAM, f) == RAM && !fclose(f));
	asked = 0;
	assert(begin() && !asked);
	assert(ram[0] == 0x11 || ram[0] == 0x22);
	assert(strstr(notices, "Battery save restored from backup."));
	assert(bb_save_end(false));
	printf("battery seal (c): an older copy the seal accepts plays, the player is told (%c)\n", ram[0] == 0x22 ? 'n' : 'o');

	/* (b) a seal and no battery candidate anywhere: never a silent empty start */
	park(BATTERY, "sdmc:/gone.sav");
	park(bbt_save_sfx(FOLDER, ".bak"), "sdmc:/gone.sav.bak");
	park(bbt_save_sfx(FOLDER, ".tmp"), "sdmc:/gone.sav.tmp");
	assert(exists(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME));
	bb_save_on_damage(NULL);
	asked = 0;
	assert(!begin());                            /* no question available: the game does not start */
	assert(!exists(BATTERY));
	bb_save_on_damage(ask);
	answer = BB_DAMAGE_BACK;
	assert(!begin() && asked == 1);              /* the question comes; Back leaves everything as it was */
	assert(!exists(BATTERY) && exists(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME));
	puts("battery seal (b): a seal with no battery anywhere asks (never a silent empty start), Back changes nothing");

	/* (d) SealCandidateOnly: the seal itself only as its .bak (a cut during its rotation): still never empty */
	assert(!rename(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME, FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME ".bak"));
	asked = 0;
	answer = BB_DAMAGE_BACK;
	assert(!begin() && asked == 1);
	puts("battery seal (d): a seal only under its .bak name still asks");

	/* (e) BackupFromOtherGeneration: the ring holds the older generation's battery; this generation's seal names
	 * other bytes: the question offers no backup and a remote-style answer cannot restore it. */
	assert(!rename(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME ".bak", FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME));
	{
		unsigned char other[RAM];
		memset(other, 0x77, RAM);
		bbp_battery_seal s;
		memset(&s, 0, sizeof s);
		memcpy(s.magic, BBP_BATTERY_SEAL_MAGIC, 8);
		uint64_t h = 14695981039346656037ull;
		for (size_t i = 0; i < RAM; i++) h = (h ^ other[i]) * 1099511628211ull;
		s.prev_size = s.next_size = RAM;
		s.prev_crc = s.next_crc = (uint32_t)crc32(0, other, RAM);
		s.prev_fnv = s.next_fnv = h;
		s.crc = (uint32_t)crc32(0, (const unsigned char *)&s, offsetof(bbp_battery_seal, crc));
		FILE *sf = fopen(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME, "wb");
		assert(sf && fwrite(&s, sizeof s, 1, sf) == 1 && !fclose(sf));
	}
	saw_backup = -1;
	answer = BB_DAMAGE_RESTORE;
	assert(!begin() && saw_backup == 0 && !exists(BATTERY));
	puts("battery seal (e): a backup of another generation is never offered or restored");

	/* (f) OlderRingEntryNamed: the ring holds this generation's older 0x11 and a newer 0x77 (another generation's
	 * bytes as far as this seal knows); the seal names 0x11: that one is offered and put back, byte for byte. */
	{
		unsigned char cur[RAM];
		memset(cur, 0x22, RAM);
		FILE *bf = fopen(BATTERY, "wb");
		assert(bf && fwrite(cur, 1, RAM, bf) == RAM && !fclose(bf));
		write_seal_for(0x22);
		assert(begin());
		play(0x77);                              /* 0x22 goes to the ring */
		play(0x78);                              /* 0x77 goes to the ring: the newest entry */
		assert(bb_save_end(false));
		assert(ring_holds(0x11) && ring_holds(0x77));
		park(BATTERY, "sdmc:/gone-f.sav");
		park(bbt_save_sfx(FOLDER, ".bak"), "sdmc:/gone-f.sav.bak");
		park(bbt_save_sfx(FOLDER, ".tmp"), "sdmc:/gone-f.sav.tmp");
	}
	write_seal_for(0x11);
	saw_backup = -1;
	answer = BB_DAMAGE_RESTORE;
	assert(begin() && saw_backup == 1 && ram[0] == 0x11 && ram[RAM - 1] == 0x11);
	assert(bb_save_end(false));
	puts("battery seal (f): the ring entry this generation's seal names is found and restored, not only the newest");

	/* (g) Unsealed: a damaged battery in a game folder with no seal: the backup is offered as unproven (the player
	 * alone may choose it; a remote never does). */
	park(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME, "sdmc:/seal-away");
	park(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME ".bak", "sdmc:/seal-away.bak");
	park(FOLDER "/Slot 1/" BBP_BATTERY_SEAL_NAME ".tmp", "sdmc:/seal-away.tmp");
	FILE *bad = fopen(BATTERY, "wb");
	assert(bad && fwrite("short", 1, 5, bad) == 5 && !fclose(bad));
	park(bbt_save_sfx(FOLDER, ".bak"), "sdmc:/bat-away.bak");
	saw_backup = saw_unproven = -1;
	answer = BB_DAMAGE_BACK;
	assert(!begin() && saw_backup == 1 && saw_unproven == 1);
	puts("battery seal (g): with no seal the backup is unproven, for the player alone");
	bb_save_damage unsealed = { .backup = true, .unproven = true }, sealed = { .backup = true };
	assert(!bb_save_damage_for_remote(unsealed).backup && bb_save_damage_for_remote(sealed).backup);
	puts("battery seal (g): a remote load is never offered the unproven backup (bb_save_damage_for_remote)");

	return 0;
}
