/* The serial of a disc whose program lies in a folder, from the disc to the save folder.
 *
 * The core's real disc check (misc.c), its per-game rules (database.c) and the app's presets read made-up discs. Then
 * saves: this version must choose and find them exactly as 0.9.6 does (the same owner code with the ID the core makes on
 * its own), in any order of the two. Built for both layouts of the save folders, on the real launch route. */
#include <assert.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "psxcommon.h"
#include "misc.h"
#include "cdrom-async.h"
#include "ppf.h"
#include "app_input.h"
#include "app_paths.h"
#include "preset_pack.h"
#include "bb_paths.h"
#include "memory_cards.h"
#include "presets.h"
#include "ps1_disc_serial.h"
#include "ps1_launch_routes.h"
#include "ps1_real_saveid.h"
#include "saveid.h"
#if BB_PS1_FOLDERS
#include "bb_gen.h"
#include "bb_progress_owner.h"
#endif

/* ---- a disc of a few sectors: the volume, SYSTEM.CNF and one program, in folders or not */
static unsigned char sectors[64][2352];
static unsigned char *read_buffer;
int cdra_readTrack(const unsigned char *time)
{
	int lba = (time[0] * 60 + time[1]) * 75 + time[2] - 150;
	if (lba < 0 || lba >= 64) return -1;
	read_buffer = sectors[lba];
	return 0;
}
void *cdra_getBuffer(void) { return read_buffer; }
int cdra_getStatus(struct CdrStat *stat) { memset(stat, 0, sizeof(*stat)); return 0; }
static unsigned char *data(int lba) { return sectors[lba] + 12; }
static unsigned entry(unsigned char *dir, unsigned at, const char *name, int lba, bool folder)
{
	unsigned n = (unsigned)strlen(name), size = 33 + n + !(n & 1);
	dir[at] = (unsigned char)size;
	dir[at + 2] = (unsigned char)lba;
	dir[at + 25] = folder ? 2 : 0;
	dir[at + 32] = (unsigned char)n;
	memcpy(dir + at + 33, name, n);
	return at + size;
}
static void make_disc(const char *program, const char *cnf)   /* cnf NULL: none, as on the first discs */
{
	memset(sectors, 0, sizeof(sectors));
	memcpy(data(4) + 60, "    Amer  ica", 13);
	memset(data(16) + 40, ' ', 32);
	memcpy(data(16) + 40, "A DISC", 6);
	unsigned char *dir = data(20);
	data(16)[158 - 156 + 156] = 20;
	unsigned at = cnf ? entry(dir, 0, "SYSTEM.CNF;1", 30, false) : 0;
	if (cnf) strcpy((char *)data(30), cnf);
	char path[64], *part = path, *next;
	snprintf(path, sizeof(path), "%s", program);
	for (int folder = 22; (next = strchr(part, '\\')); folder += 2, part = next + 1) {
		*next = 0;
		entry(dir, at, part, folder, true);
		dir = data(folder);
		at = 0;
	}
	entry(dir, at, part, 40, false);
	memcpy(data(40), "PS-X EXE", 8);
	data(40)[29] = 8;
}

/* ---- the frontend around the core's disc check, as emu.c and ps1_controls.c have it */
PcsxConfig Config;
static bool today;          /* false: 0.9.6, whose app does nothing with the program's path */
static char rules_id[10];   /* the ID the core's per-game rules saw */
static bool preset_found;
void input_touch_disc_log(const char *message)
{
	if (today) game_presets_core_log(message);
	else saveid_disc_id[0] = card_disc_id[0] = 0;
	if (strncmp(message, "CD-ROM ID: ", 11)) return;
	game_presets_disc_log(message);
	preset_found = strcmp(game_preset_source(), "none") != 0;
}
void SysPrintf(const char *format, ...)
{
	char line[512];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	input_touch_disc_log(line);
}
void __real_Apply_Hacks_Cdrom(void);
void __wrap_Apply_Hacks_Cdrom(void) { memcpy(rules_id, CdromId, sizeof(rules_id)); __real_Apply_Hacks_Cdrom(); }
char card_disc_id[12];
void log_printf(const char *format, ...) { (void)format; }
void FreePPFCache(void) {}
void BuildPPFCache(const char *name) { (void)name; }
void CheckPPFCache(unsigned char *buffer, unsigned char m, unsigned char s, unsigned char f) { (void)buffer; (void)m; (void)s; (void)f; }

static void start_disc(const char *program, const char *cnf)
{
	make_disc(program, cnf);
	Config.PsxAuto = 1;
	assert(!CheckCdrom());
}
/* owner: the ID the saves go by when it is another one; card: the same, as a "Per disc" card has it */
static void expect(const char *program, const char *boot, const char *id, const char *owner, const char *card, bool preset)
{
	char cnf[128];
	if (boot) snprintf(cnf, sizeof(cnf), "%s\r\nTCB = 4\r\n", boot);
	today = true;
	start_disc(program, boot ? cnf : NULL);
	if (strcmp(CdromId, id) || strcmp(rules_id, id) || strcmp(saveid_disc_id, owner) || strcmp(card_disc_id, card) || preset_found != preset) {
		fprintf(stderr, "%s: ID %s (the core's rules saw %s), saves by '%s', card '%s', preset %d; expected %s, '%s', '%s', %d\n",
			program, CdromId, rules_id, saveid_disc_id, card_disc_id, preset_found, id, owner, card, preset);
		exit(1);
	}
}
/* a disc that leaves an old ID for both kinds of saves and a core rule behind: the next one must not have them */
static void folder_disc(void)
{
	expect("GAME\\SLUS_008.23;1", "BOOT=cdrom:GAME\\SLUS_008.23;1", "SLUS00823", "GAMESLUS0", "GAMESLUS-0", false);
	assert(Config.hacks.gpu_slow_list_walking);
}
static void test_parser(void)
{
	/* in a folder: the last part of the path is the serial, for the presets and for the core's rules */
	expect("TEKKEN3\\SLUS_004.02;1", "BOOT = cdrom:\\TEKKEN3\\SLUS_004.02;1", "SLUS00402", "TEKKEN3SL", "TEKKEN-3SL", true);
	folder_disc();
	expect("A\\B\\SLPS_010.01;1", "BOOT = cdrom:\\A\\B\\SLPS_010.01;1", "SLPS01001", "ABSLPS010", "ABSLPS-010", false);
	assert(!Config.hacks.gpu_slow_list_walking);
	/* small letters in SYSTEM.CNF: capitals for the rules, the old spelling for the saves */
	expect("GAME\\SLUS_008.23;1", "BOOT = cdrom:\\game\\slus_008.23;1", "SLUS00823", "gameslus0", "gameslus-0", false);
	assert(Config.hacks.gpu_slow_list_walking);
	/* the folder looks like a serial itself */
	expect("ABCD_123.45\\SLUS_008.23;1", "BOOT = cdrom:\\ABCD_123.45\\SLUS_008.23;1", "SLUS00823", "ABCD12345", "ABCD-12345", false);
	assert(Config.hacks.gpu_slow_list_walking);
	folder_disc();
	expect("SLUS_008.23\\SLUS_008.23;1", "BOOT = cdrom:\\SLUS_008.23\\SLUS_008.23;1", "SLUS00823", "", "", false);
	/* the old ID has no digit, or begins with one: the "Per disc" card's name as the core makes it */
	expect("ABCDEFGHI\\SLUS_008.23;1", "BOOT = cdrom:\\ABCDEFGHI\\SLUS_008.23;1", "SLUS00823", "ABCDEFGHI", "ABCDEFGHI", false);
	expect("123456789\\SLUS_008.23;1", "BOOT = cdrom:\\123456789\\SLUS_008.23;1", "SLUS00823", "123456789", "-123456789", false);
	/* the next disc is a common one: nothing is left of the last */
	folder_disc();
	expect("SLUS_004.02;1", "BOOT = cdrom:\\SLUS_004.02;1", "SLUS00402", "", "", true);
	assert(!Config.hacks.gpu_slow_list_walking);
	/* the same with a disc between them that has no program */
	folder_disc();
	make_disc("README.TXT;1", NULL);
	assert(CheckCdrom() == -1);
	expect("SLUS_004.02;1", "BOOT = cdrom:\\SLUS_004.02;1", "SLUS00402", "", "", true);
	/* EXE\, which the core itself leaves out */
	folder_disc();
	expect("EXE\\SCUS_946.08;1", "BOOT = cdrom:\\EXE\\SCUS_946.08;1", "SCUS94608", "", "", false);
	/* no SYSTEM.CNF */
	folder_disc();
	expect("PSX.EXE;1", NULL, "SLUS99999", "", "", false);
	/* the last part is no serial, or a serial and one letter more: the ID stays what it was */
	folder_disc();
	expect("GAME\\MAIN.EXE;1", "BOOT = cdrom:\\GAME\\MAIN.EXE;1", "GAMEMAINE", "", "", false);
	expect("SLUS_123.45\\MAIN.EXE;1", "BOOT = cdrom:\\SLUS_123.45\\MAIN.EXE;1", "SLUS12345", "", "", false);
	expect("GAME\\SLUS_008.23X;1", "BOOT = cdrom:\\GAME\\SLUS_008.23X;1", "GAMESLUS0", "", "", false);
	assert(!Config.hacks.gpu_slow_list_walking);
}

/* ---- saves: 0.9.6, this version, 0.9.6 again */
bool ps1_settings_identity(const char *path, const char *base, char *name, size_t cap, char serial[10]);
static unsigned refusals;
void config_game_begin(const char *game) { (void)game; }
void ui_confirm_ok(const char *title, const char *message, bool show) { (void)title; (void)message; (void)show; refusals++; }
void dev_game_ended(bool ok) { (void)ok; }
bool cards_question(void) { return true; }

static void put(const char *path, const char *text)
{
	char dir[PATH_LEN];
	snprintf(dir, sizeof(dir), "%s", path);
	for (char *p = strchr(dir + 1, '/'); p; p = strchr(p + 1, '/')) { *p = 0; mkdir(dir, 0777); *p = '/'; }
	FILE *f = fopen(path, "wb");
	assert(f && fputs(text, f) >= 0 && !fclose(f));
}
static void sized(const char *path, long size)
{
	put(path, "");
	assert(!truncate(path, size));
}
/* every file under the app's folders and what is in it, sorted */
static int by_name(const struct dirent **a, const struct dirent **b) { return strcmp((*a)->d_name, (*b)->d_name); }
static void listing(const char *dir, FILE *out)
{
	struct dirent **e;
	int n = scandir(dir, &e, NULL, by_name);
	for (int i = 0; i < n; i++) {
		char path[PATH_LEN * 2];
		struct stat st;
		snprintf(path, sizeof(path), "%s/%s", dir, e[i]->d_name);
		if (e[i]->d_name[0] != '.' && !stat(path, &st)) {
			if (S_ISDIR(st.st_mode)) listing(path, out);
			else {
				unsigned long h = 5381;
				FILE *f = fopen(path, "rb");
				assert(f);
				for (int c; (c = fgetc(f)) != EOF;) h = h * 33 + (unsigned)c;
				fclose(f);
				fprintf(out, "%s %ld %lx\n", path, (long)st.st_size, h);
			}
		}
		free(e[i]);
	}
	if (n >= 0) free(e);
}
static char *card_now(void)
{
	char *text = NULL;
	size_t size;
	FILE *out = open_memstream(&text, &size);
	listing("sdmc:/3ds", out);
	fclose(out);
	return text;
}
static char *text_of(const char *path)
{
	static char text[4096];
	FILE *f = fopen(path, "rb");
	size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
	if (f) fclose(f);
	text[n] = 0;
	return text;
}

/* run_game's order: the name before loading, the core reads the disc, the name after it. true: a new name was made */
static bool play(bool now, const char *disc, const char *program, char name[PATH_LEN])
{
	char cnf[128];
	bool created = false;
	refusals = 0;
	PS1_SAVEID_BEGIN(disc, NULL, name, PATH_LEN);
	PS1_SETTINGS_BEGIN(name);
	assert(!saveid_unreadable);
	today = now;
	snprintf(cnf, sizeof(cnf), "BOOT = cdrom:\\%s\r\n", program);
	start_disc(program, cnf);
	if (PS1_SAVEID_CONFIRM(CdromId, name, PATH_LEN, &created) || saveid_provisional) PS1_SETTINGS_BEGIN(name);
	assert(PS1_CARDS_QUESTION() && !refusals && !saveid_unreadable && !saveid_unrecorded);
	return created;
}
static void boot_card(void)
{
	mkdir("sdmc:", 0777);
	mkdir("sdmc:/3ds", 0777);
	mkdir(BBP_ROOT, 0777);
#if BB_PS1_FOLDERS
	mkdir(BB_PROGRESS_ROOT, 0777);
	assert(bbg_boot(BB_PROGRESS_ROOT));
#endif
}
static void leave(void)
{
	PS1_GAME_ENDED(true);
#if BB_PS1_FOLDERS
	bbp_session_end();
#endif
}
static void need(bool ok, const char *what)
{
	if (ok) return;
	fprintf(stderr, "saves: %s\n", what);
	exit(1);
}
#define GAME "Tekken 3 (USA) (Track 1)"
#define DISC "sdmc:/roms/psx/Tekken 3 (USA)/" GAME ".bin"
#define PROGRAM "TEKKEN3\\SLUS_004.02;1"
#define RECORD(name) BBP_SAVES_DIR "/" name ".id"

/* A player of 0.9.6, the update, and back: the same name, and not one byte of any file changes. */
static void test_saves(void)
{
	char name[PATH_LEN], serial[10];
	sized(DISC, 6325327);
	put(BBP_STATES_DIR "/" GAME BBP_LOOSE_AUTO_EXT, "continue");
	put(BBP_STATES_DIR "/" GAME ".st0", "postcard");
	put(BBP_GAMES_DIR "/" GAME ".ini", "smooth=1\n");
	put(BBP_CHEATS_DIR "/" GAME ".cht", "cheat0_desc = \"x\"\n");
	put(BBP_SAVES_DIR "/TEKKEN-3SL_1.mcd", "a per disc card");
	for (int i = 0; i < 2; i++) {   /* with folders: the game moves into its own */
		play(false, DISC, PROGRAM, name);
		leave();
	}
	assert(!strcmp(text_of(RECORD(GAME)), "# BreadBox: the game these saves belong to\nversion=1\nsize=6325327\n"
		"disc=/roms/psx/tekken 3 (usa)/tekken 3 (usa) (track 1).bin\n"));   /* 0.9.6 knows no serial for it */
	char *before = card_now();
	for (int i = 0; i < 3; i++) {
		bool now = i != 2;
		need(!play(now, DISC, PROGRAM, name) && !strcmp(name, GAME), now ? "the update gives the game another name" : "0.9.6 gives it another name after the update");
#if BB_PS1_FOLDERS
		assert(ps1_progress_active_dir());
#endif
		leave();
		char *after = card_now();
		need(!strcmp(before, after), now ? "the update changed a file" : "0.9.6 changed a file after the update");
		free(after);
	}
	free(before);
	/* Save Slots: with no serial on record it reads the disc, as in 0.9.6 */
	assert(ps1_settings_identity(DISC, NULL, name, sizeof(name), serial) && !strcmp(name, GAME) && !serial[0]);

	/* The image converted to another size: 0.9.6 takes it for another game (known). Both versions must take it for the same. */
	char other[PATH_LEN];
	sized(DISC, 4000000);
	need(play(true, DISC, PROGRAM, other) && !strncmp(other, GAME " [", sizeof(GAME) + 1) && !strstr(other, "SLUS00402"), "a converted image does not get 0.9.6's name");
	leave();
	for (int now = 0; now < 2; now++) {
		need(!play(now, DISC, PROGRAM, name) && !strcmp(name, other), "a converted image changes its name between the versions");
		leave();
	}
}

/* Two games in files of one name. Every start adds its mark to the memory card and the Continue point it finds. What each
 * start finds, and under which name, is written down. */
static void starts(const char *a, const char *b, long size_a, long size_b, bool mixed, FILE *log)
{
	static const struct { char game; bool now; } order[] = {{'B', false}, {'A', true}, {'B', true}, {'B', false}, {'B', true}, {'A', false}, {'A', true}};
	sized("sdmc:/roms/a/game.bin", size_a);
	sized("sdmc:/roms/b/game.bin", size_b);
	for (unsigned i = 0; i < sizeof(order) / sizeof(*order); i++) {
		char name[PATH_LEN], path[PATH_LEN], text[1100];
		bool first = order[i].game == 'A';
		bool created = play(mixed && order[i].now, first ? "sdmc:/roms/a/game.bin" : "sdmc:/roms/b/game.bin", first ? a : b, name);
		fprintf(log, "start %u, %c: '%s'%s\n", i + 1, order[i].game, name, created ? " (new)" : "");
		static const char *const kinds[][2] = {{BBP_SAVES_DIR, ".srm"}, {BBP_STATES_DIR, BBP_LOOSE_AUTO_EXT}};
		for (int k = 0; k < 2; k++) {
			int n = PS1_ROUTE_PATH(path, sizeof(path), kinds[k][0], name, kinds[k][1]);
			assert(n > 0 && n < (int)sizeof(path));
			snprintf(text, sizeof(text), "%.1000s", text_of(path));
			fprintf(log, "  %s has [%s]\n", path, text);
			snprintf(text + strlen(text), 16, "%c%u%c ", order[i].game, i + 1, k ? 's' : 'c');
			put(path, text);
		}
		leave();
	}
}
static char *played(const char *folder, const char *a, const char *b, long size_a, long size_b, bool mixed)
{
	char log[64];
	snprintf(log, sizeof(log), "%s.txt", folder);
	pid_t child = fork();
	assert(child >= 0);
	if (!child) {   /* a card of its own */
		FILE *f = fopen(log, "w");
		assert(f && !mkdir(folder, 0777) && !chdir(folder));
		boot_card();
		starts(a, b, size_a, size_b, mixed, f);
		_exit(fclose(f) ? 3 : 0);
	}
	int status;
	assert(waitpid(child, &status, 0) == child && WIFEXITED(status));
	need(!WEXITSTATUS(status), "a start failed");
	return strdup(text_of(log));
}
static void test_two_games(void)
{
	static const struct { const char *what, *a, *b; long size_a, size_b; const char *last; } pairs[] = {
		/* as in 0.9.6, two such games of one size and one file name share their saves: nothing tells them apart */
		{"both in a folder, one size", "GAME\\SLUS_008.23;1", "GAME\\SLUS_004.02;1", 5000, 5000, "B1c A2c B3c B4c B5c A6c "},
		{"one in a folder, one size", "SLUS_008.23;1", "GAME\\SLUS_004.02;1", 5000, 5000, "B1c A2c B3c B4c B5c A6c "},
		{"both in a folder, two sizes", "GAME\\SLUS_008.23;1", "GAME\\SLUS_004.02;1", 5000, 7000, "A2c A6c "},
		{"folders that look like serials", "ABCD_123.45\\SLUS_008.23;1", "ABCD_678.90\\SLUS_004.02;1", 5000, 5000, "A2c A6c "},
	};
	for (unsigned i = 0; i < sizeof(pairs) / sizeof(*pairs); i++) {
		char dir[32];
		snprintf(dir, sizeof(dir), "old%u", i);
		char *old = played(dir, pairs[i].a, pairs[i].b, pairs[i].size_a, pairs[i].size_b, false);
		snprintf(dir, sizeof(dir), "mixed%u", i);
		char *mixed = played(dir, pairs[i].a, pairs[i].b, pairs[i].size_a, pairs[i].size_b, true);
		if (strcmp(old, mixed)) {
			fprintf(stderr, "saves: two games, %s: 0.9.6 alone\n%s0.9.6 and this version in turn\n%s", pairs[i].what, old, mixed);
			exit(1);
		}
		char want[64];
		snprintf(want, sizeof(want), "has [%s]", pairs[i].last);
		if (!strstr(strstr(old, "start 7"), want)) {
			fprintf(stderr, "saves: two games, %s: the last start does not find %s\n%s", pairs[i].what, want, old);
			exit(1);
		}
		free(old);
		free(mixed);
	}
}

int main(int argc, char **argv)
{
	assert(argc == 3 && !chdir(argv[2]));
	game_presets_init(argv[1], NULL);
	test_parser();
	test_two_games();
	boot_card();
	test_saves();
	printf("ps1-disc-serial: discs of every kind, saves chosen and found as in 0.9.6 in every order, %s: pass\n",
		BB_PS1_FOLDERS ? "game folders" : "loose files");
	return 0;
}
