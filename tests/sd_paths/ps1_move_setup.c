/* Host proof of Setup's first-start PlayStation move on a real 0.9.5 card layout (the shapes Azahar found a hole
 * in, 2026-12-10): the same batch Setup runs (bbm_move_all_planned: shared cards first, then every game through
 * plan_scope / plan_path / move_path), then every 0.9.5 progress file of every game must be in its folder,
 * byte for byte, and no receipt may name less than the game's 0.9.5 files.
 * Games: Atlas, Bravo (one disc), Chrono (2 discs) and Delta (4 discs) with per-disc cards, Echo with a damaged
 * (512-byte) card, shared cards used by all, and the stray files a real card holds (saves/playlog.ini.tmp).
 * Also: a file the inventory saw that is gone when the copy runs stops that game's move (no receipt), and the
 * next move takes it. */
#define _GNU_SOURCE
#include "ps1_move.h"
#include "ps1_progress_paths.h"
#include "ps1_launch_route.h"
#include "saveid.h"
#include "question_text.h"
#include "bb_move.h"
#include "history.h"
#include "safefile.h"
#include "../common/fat_card.h"
#include "ps1_real_saveid.h"
#include "bb_gen.h"
#include "bb_progress_files.h"
#include "bb_progress_owner.h"
#include "bb_slot_store.h"
#include "../../app/services/bb_gen_internal.h"
#include "bb_slot_wire.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include <fcntl.h>
#include <stdarg.h>

#define CRASH_KEY "Crash Bandicoot (USA)"
#define CRASH_DISC "sdmc:/roms/psx/" CRASH_KEY "/" CRASH_KEY
#include "move_requests.h"

void log_printf(const char *format, ...) { (void)format; }

typedef struct { char path[400]; unsigned char *data; size_t size; } file_t;
static file_t files[160];
static unsigned nfiles;

static void mkparents(const char *path)
{
	char dir[400];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = strchr(dir + 1, '/'); p; p = strchr(p + 1, '/')) {
		*p = 0;
		__real_mkdir(dir, 0777);
		*p = '/';
	}
}

static void write_file(const char *path, const void *data, size_t size)
{
	mkparents(path);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(data, 1, size, f) == size && !fclose(f));
}

static void put(const char *path, size_t size, unsigned seed)
{
	assert(nfiles < sizeof files / sizeof *files);
	file_t *f = &files[nfiles++];
	snprintf(f->path, sizeof f->path, "%s", path);
	f->data = malloc(size);
	f->size = size;
	assert(f->data);
	for (size_t i = 0; i < size; i++) f->data[i] = (unsigned char)(seed * 31 + i * 7 + (i >> 8));
	write_file(path, f->data, size);
}

static void put_card(const char *path, unsigned seed, size_t size)
{
	assert(nfiles < sizeof files / sizeof *files);
	file_t *f = &files[nfiles++];
	snprintf(f->path, sizeof f->path, "%s", path);
	f->data = calloc(1, 131072);
	f->size = size;
	assert(f->data);
	f->data[0] = 'M';
	f->data[1] = 'C';
	for (int fr = 0; fr < 16; fr++) {
		unsigned char x = 0;
		for (int i = 0; i < 127; i++) x ^= f->data[fr * 128 + i];
		f->data[fr * 128 + 127] = x;
	}
	for (size_t i = 8192; i < 16384; i++) f->data[i] = (unsigned char)(seed + i);
	write_file(path, f->data, size);
}

static const file_t *find(const char *path)
{
	for (unsigned i = 0; i < nfiles; i++)
		if (!strcmp(files[i].path, path)) return &files[i];
	return NULL;
}

static bool same(const char *path, const file_t *want)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	unsigned char *got = malloc(want->size + 1);
	size_t n = fread(got, 1, want->size + 1, f);
	fclose(f);
	bool ok = n == want->size && !memcmp(got, want->data, want->size);
	free(got);
	return ok;
}

typedef struct { const char *save, *stem, *serial, *disc_dir; unsigned ndiscs, seed; size_t disc_size; } game_t;
static const game_t games[] = {
	{"Atlas", "Atlas", "BBPS91741", "atlas", 1, 10, 65536},
	{"Bravo", "Bravo", "BBPS91742", "bravo", 1, 40, 67584},
	{"Chrono (Disc 1)", "Chrono", "BBPS91751", "chrono", 2, 70, 69632},
	{"Delta (Disc 1)", "Delta", "BBPS91861", "delta", 4, 100, 75776},
	{"Echo", "Echo", "BBPS91971", "echo", 1, 130, 83968},
};
enum { NGAMES = sizeof games / sizeof *games };
static char paths[NGAMES][256];

static void seed_card(void)
{
	char p[320];
	for (unsigned g = 0; g < NGAMES; g++) {
		const game_t *G = &games[g];
		for (unsigned d = 1; d <= G->ndiscs; d++) {
			char stem[96], bin[160], cue[160], cue_text[256];
			if (G->ndiscs > 1) snprintf(stem, sizeof stem, "%s (Disc %u)", G->stem, d);
			else snprintf(stem, sizeof stem, "%s", G->stem);
			snprintf(bin, sizeof bin, "sdmc:/roms/%s.bin", stem);
			snprintf(cue, sizeof cue, "sdmc:/roms/%s.cue", stem);
			unsigned char *disc = calloc(1, G->disc_size);
			assert(disc);
			for (size_t i = 0; i < G->disc_size; i++) disc[i] = (unsigned char)(G->seed + d + i * 13);
			write_file(bin, disc, G->disc_size);
			free(disc);
			int n = snprintf(cue_text, sizeof cue_text, "FILE \"%s.bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n", stem);
			write_file(cue, cue_text, (size_t)n);
			if (d == 1) snprintf(paths[g], sizeof paths[g], "%s", cue);
		}
		/* The owner record 0.9.5 wrote (dumped from the Azahar run). */
		char rec[512];
		int n = snprintf(rec, sizeof rec, "# BreadBox: the game these saves belong to\nversion=1\nsize=%zu\nfirst=%s\nserial=%s\ndisc=/roms/%s%s.bin\n",
			G->disc_size, G->serial, G->serial, G->disc_dir, G->ndiscs > 1 ? " (disc 1)" : "");
		snprintf(p, sizeof p, BBP_SAVES_DIR "/%s.id", G->save);
		write_file(p, rec, (size_t)n);
		snprintf(p, sizeof p, BBP_SAVES_DIR "/%s.srm", G->save);
		put_card(p, G->seed, g == 4 ? 512 : 131072);   /* Echo's card was already damaged in 0.9.5 */
		static const char *const states[] = {".sta", ".sta.thm", ".st0", ".st0.thm", ".st11", ".st11.thm"};
		for (unsigned s = 0; s < 6; s++) {
			snprintf(p, sizeof p, BBP_STATES_DIR "/%s%s", G->save, states[s]);
			put(p, strstr(states[s], ".thm") ? 4096 : 95000 + s, G->seed + s + 1);
		}
		snprintf(p, sizeof p, BBP_GAMES_DIR "/%s.ini", G->save);
		put(p, 9, G->seed);
		snprintf(p, sizeof p, BBP_CHEATS_DIR "/%s.cht", G->save);
		put(p, 84, G->seed + 9);
		snprintf(p, sizeof p, BBP_CHEATS_DIR "/%s.codes", G->save);
		put(p, 17, G->seed + 10);
		if (G->ndiscs > 1) {   /* the per-disc card of the disc the owner record names */
			snprintf(p, sizeof p, BBP_SAVES_DIR "/BBPS-9%.4s_1.mcd", G->serial + 5);
			put_card(p, G->seed + 21, 131072);
		}
	}
	put_card(BBP_SAVES_DIR "/pcsx-card1.mcd", 201, 131072);
	put_card(BBP_SAVES_DIR "/pcsx-card2.mcd", 202, 131072);
	write_file(BBP_SAVES_DIR "/playlog.ini.tmp", "x", 1);
}

/* Setup's batch (app/services/setup_save_move.c): the catalog's games (no shared-card item: the shared cards stay). */
static bool plan_item(unsigned index, char *title, size_t cap, unsigned *planned, unsigned *receipted, void *context)
{
	(void)context;
	bb_move_plan plan;
	snprintf(title, cap, "item %u", index);
	if (!index) ps1_plan_scope(true);
	bool probe = !strcmp(paths[index], "sdmc:/roms/After.cue");
	counting = probe;
	bool ok = ps1_plan_path(paths[index], &plan);
	if (probe) {
		printf("upgrade plan: %u stats including %u backup files\n", io.stats, io.ring_stats);
		assert(!io.ring_stats);
		memset(&io, 0, sizeof io);
		counting = false;
	}
	*planned = plan.files;
	*receipted = plan.receipted;
	return ok;
}

static bbm_one move_item(unsigned index, void *context)
{
	(void)context;
	ps1_plan_scope(false);
	counting = index == 1 && !strcmp(paths[1], "sdmc:/roms/After.cue");
	bbm_one result = (bbm_one)ps1_move_path(paths[index]);
	if (counting) report_requests();
	counting = false;
	return result;
}

/* 0.9.5 file -> its place in the game folder (ps1_move_item), or NULL. */
static bool target_of(const char *old, const game_t *G, char *rel, size_t cap)
{
	const char *leaf = strrchr(old, '/') + 1;
	size_t kl = strlen(G->save);
	if (!strncmp(old, BBP_SAVES_DIR "/", sizeof BBP_SAVES_DIR)) {
		if (!strncmp(leaf, G->save, kl) && !strcmp(leaf + kl, ".srm")) return snprintf(rel, cap, "Slot 1/Memory card 1.mcr") > 0;
		return false;
	}
	if (strncmp(leaf, G->save, kl) || leaf[kl] != '.') return false;
	const char *ext = leaf + kl;
	if (!strncmp(old, BBP_STATES_DIR "/", sizeof BBP_STATES_DIR)) {
		bool thm = strstr(ext, ".thm") != NULL;
		if (!strncmp(ext, ".sta", 4)) return snprintf(rel, cap, "Slot 1/Continue.state%s", thm ? ".thm" : "") > 0;
		return snprintf(rel, cap, "Slot 1/Postcard %d.state%s", atoi(ext + 3) + 1, thm ? ".thm" : "") > 0;
	}
	if (!strcmp(ext, ".ini")) return snprintf(rel, cap, "Settings.ini") > 0;
	if (!strcmp(ext, ".cht")) return snprintf(rel, cap, "Cheats.cht") > 0;
	return false;   /* .codes becomes Cheats on.ini through the cheats converter: checked for presence */
}

/* A listed file that the copy cannot carry must stop the move before anything is published. */
static void test_listed_file_never_left_behind(void)
{
	const char *disc = "sdmc:/roms/Foxtrot.bin";
	const char *card = BBP_SAVES_DIR "/Foxtrot.srm", *hidden = BBP_SAVES_DIR "/hidden-card";
	const char *rec = "# BreadBox: the game these saves belong to\nversion=1\nsize=4096\nfirst=BBPS91981\nserial=BBPS91981\ndisc=/roms/foxtrot.bin\n";
	unsigned char block[4096];
	memset(block, 0x5a, sizeof block);
	write_file(disc, block, sizeof block);
	write_file(BBP_SAVES_DIR "/Foxtrot.id", rec, strlen(rec));
	put_card(card, 77, 131072);
	put(BBP_STATES_DIR "/Foxtrot.sta", 50000, 78);
	ps1_plan_scope(true);
	bb_move_plan plan;
	assert(ps1_plan_path(disc, &plan) && plan.files == 2);
	assert(!rename(card, hidden));                     /* gone between the plan and the copy */
	assert(ps1_move_path(disc) == 2);                  /* stays on the 0.9.5 layout, nothing published */
	char folder[512];
	assert(ps1_route_for_save(disc, "Foxtrot", folder, sizeof folder) == BBP_ROUTE_LEGACY);
	assert(!rename(hidden, card));
	ps1_plan_scope(true);
	assert(ps1_plan_path(disc, &plan) && plan.files == 2);
	assert(ps1_move_path(disc) == 0);
	ps1_plan_scope(false);
	assert(ps1_route_for_save(disc, "Foxtrot", folder, sizeof folder) == BBP_ROUTE_NEW);
	char moved[600];
	snprintf(moved, sizeof moved, "%s/Slot 1/Memory card 1.mcr", folder);
	assert(same(moved, find(card)));
	printf("ps1-move-setup: a listed card gone at copy time stops the move; the next move takes it\n");

	/* The card goes but its .bak stays: the file and its .bak are counted apart. */
	const char *ldisc = "sdmc:/roms/Lima.bin";
	const char *lcard = BBP_SAVES_DIR "/Lima.srm", *lbak = BBP_SAVES_DIR "/Lima.srm.bak";
	const char *lrec = "# BreadBox: the game these saves belong to\nversion=1\nsize=4096\nfirst=BBPS91982\nserial=BBPS91982\ndisc=/roms/lima.bin\n";
	memset(block, 0x5b, sizeof block);
	write_file(ldisc, block, sizeof block);
	write_file(BBP_SAVES_DIR "/Lima.id", lrec, strlen(lrec));
	put_card(lcard, 79, 131072);
	put_card(lbak, 80, 131072);
	put(BBP_STATES_DIR "/Lima.sta", 50000, 81);
	ps1_plan_scope(true);
	assert(ps1_plan_path(ldisc, &plan) && plan.files == 3);
	assert(!rename(lcard, hidden));
	assert(ps1_move_path(ldisc) == 2);
	assert(ps1_route_for_save(ldisc, "Lima", folder, sizeof folder) == BBP_ROUTE_LEGACY);
	assert(!rename(hidden, lcard));
	ps1_plan_scope(true);
	assert(ps1_plan_path(ldisc, &plan) && plan.files == 3);
	assert(ps1_move_path(ldisc) == 0);
	ps1_plan_scope(false);
	assert(ps1_route_for_save(ldisc, "Lima", folder, sizeof folder) == BBP_ROUTE_NEW);
	snprintf(moved, sizeof moved, "%s/Slot 1/Memory card 1.mcr", folder);
	assert(same(moved, find(lcard)));
	snprintf(moved, sizeof moved, "%s/Slot 1/Memory card 1.mcr.bak", folder);
	assert(same(moved, find(lbak)));
	printf("ps1-move-setup: a card gone with its .bak left stops the move; the next move takes both\n");
}

/* An old PlayStation card that appears after the move (0.9.5 played on, or a card a move left behind before the
 * items_exact guard) is a change of the old copy: the owner's rule (2026-12-04) asks once for that game, both sides
 * are kept and nothing is replaced until the player answers. */
static unsigned questions;
static bbm_legacy_choice hold_answer(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)info;
	(void)ctx;
	questions++;
	return BBM_CHOICE_HOLD;
}

static void test_card_appearing_after_move_asks(void)
{
	const char *disc = "sdmc:/roms/Golf.bin";
	const char *rec = "# BreadBox: the game these saves belong to\nversion=1\nsize=4096\nfirst=BBPS91991\nserial=BBPS91991\ndisc=/roms/golf.bin\n";
	unsigned char block[4096];
	memset(block, 0x3c, sizeof block);
	write_file(disc, block, sizeof block);
	write_file(BBP_SAVES_DIR "/Golf.id", rec, strlen(rec));
	put(BBP_STATES_DIR "/Golf.sta", 40000, 90);
	assert(ps1_move_path(disc) == 0);                   /* moved without a card */
	char folder[512], card[600];
	assert(ps1_route_for_save(disc, "Golf", folder, sizeof folder) == BBP_ROUTE_NEW);
	snprintf(card, sizeof card, "%s/Slot 1/Memory card 1.mcr", folder);
	put_card(BBP_SAVES_DIR "/Golf.srm", 91, 131072);    /* an old card after the move */
	/* Setup's batch never asks: with the player's cards installed on this thread
	 * (the menu thread's role), the batch route still asks nothing; the game is held, nothing copied */
	static const bbm_cards cards = {.ask = hold_answer};
	bbm_set_cards(&cards);
	questions = 0;
	ps1_plan_scope(true);
	assert(ps1_move_path(disc) == 3 && !questions);
	ps1_plan_scope(false);
	bbm_set_cards(NULL);
	assert(access(card, F_OK) != 0 && errno == ENOENT);
	/* the player's start asks, once */
	bbm_set_legacy_choice_handler(hold_answer, NULL);
	(void)ps1_launch_progress_for_save(disc, "Golf");
	ps1_progress_clear();
	bbp_session_end();
	bbm_set_legacy_choice_handler(NULL, NULL);
	assert(questions == 1);
	assert(access(card, F_OK) != 0 && errno == ENOENT);  /* nothing taken without the answer */
	assert(same(BBP_SAVES_DIR "/Golf.srm", find(BBP_SAVES_DIR "/Golf.srm")));
	printf("ps1-move-setup: an old card that appears after the move: Setup's batch holds it, the start asks once; both kept\n");
}

/* On a FAT card "saves" and "Saves" are one folder, so the old saves listing also shows the folder layout's
 * "PlayStation" and "Backups" folders. A game whose save name is one of them still moves once, and its next
 * launches find nothing old left to move (tools/build/host-tests-fat.sh runs it where the two are one folder). */
static void test_game_named_like_a_new_folder(void)
{
	const char *disc = "sdmc:/roms/PlayStation.bin";
	const char *rec = "# BreadBox: the game these saves belong to\nversion=1\nsize=4096\nfirst=BBPS91993\nserial=BBPS91993\ndisc=/roms/playstation.bin\n";
	unsigned char block[4096];
	memset(block, 0x3e, sizeof block);
	write_file(disc, block, sizeof block);
	write_file(BBP_SAVES_DIR "/PlayStation.id", rec, strlen(rec));
	put_card(BBP_SAVES_DIR "/PlayStation.srm", 95, 131072);
	put(BBP_STATES_DIR "/PlayStation.sta", 30000, 96);
	int first = ps1_move_path(disc);
	if (first) fprintf(stderr, "ps1-move-setup: first move of \"PlayStation\" returned %d\n", first);
	assert(first == 0);
	for (int i = 0; i < 2; i++) {
		assert(ps1_launch_progress_for_save(disc, "PlayStation") == BBP_ROUTE_NEW);
		char card[600];
		snprintf(card, sizeof card, "%s/Slot 1/Memory card 1.mcr", ps1_progress_active_dir());
		assert(same(card, find(BBP_SAVES_DIR "/PlayStation.srm")));
		ps1_progress_clear();
		bbp_session_end();   /* main.c ends the game's reservation after every game */
	}
	int again = ps1_move_path(disc);
	if (again) fprintf(stderr, "ps1-move-setup: move of the moved \"PlayStation\" returned %d\n", again);
	assert(again == 0);
	printf("ps1-move-setup: a game saved as \"PlayStation\" moves once and stays moved\n");
}

/* On a FAT card the 0.9.5 "saves" folder also shows the folder layout's Saves entries and 0.9.5's own cartridge
 * folders: PlayStation, Game Boy Advance, Backups, .bb-fence, gba, gb, nes. None is PlayStation progress: with only
 * them there is nothing to move, and a game beside them moves exactly its own files, launch after launch. */
static void test_folders_in_saves_are_not_progress(void)
{
	static const char *const dirs[] = {"PlayStation", "Game Boy Advance", "Backups", ".bb-fence", "gba", "gb", "nes"};
	char p[320];
	for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) {
		snprintf(p, sizeof p, BBP_SAVES_DIR "/%s", dirs[i]);
		mkparents(p);
		assert(!test_mkdir(p, 0777));
		snprintf(p, sizeof p, BBP_SAVES_DIR "/%s/Kilo.srm", dirs[i]);   /* even a file named like the game inside */
		write_file(p, "inside", 6);
	}
	ps1_plan_scope(true);
	assert(!ps1_has_legacy());
	ps1_plan_scope(false);
	assert(!ps1_has_legacy());

	const char *disc = "sdmc:/roms/Kilo.bin";
	const char *rec = "# BreadBox: the game these saves belong to\nversion=1\nsize=4096\nfirst=BBPS91994\nserial=BBPS91994\ndisc=/roms/kilo.bin\n";
	unsigned char block[4096];
	memset(block, 0x3f, sizeof block);
	write_file(disc, block, sizeof block);
	write_file(BBP_SAVES_DIR "/Kilo.id", rec, strlen(rec));
	put_card(BBP_SAVES_DIR "/Kilo.srm", 97, 131072);
	put(BBP_STATES_DIR "/Kilo.sta", 30000, 98);
	assert(ps1_has_legacy());
	ps1_plan_scope(true);
	bb_move_plan plan;
	assert(ps1_plan_path(disc, &plan) && plan.files == 2);
	assert(ps1_move_path(disc) == 0);
	ps1_plan_scope(false);
	bbm_set_legacy_choice_handler(hold_answer, NULL);
	questions = 0;
	for (int i = 0; i < 2; i++) {
		assert(ps1_launch_progress_for_save(disc, "Kilo") == BBP_ROUTE_NEW);
		char card[600];
		snprintf(card, sizeof card, "%s/Slot 1/Memory card 1.mcr", ps1_progress_active_dir());
		assert(same(card, find(BBP_SAVES_DIR "/Kilo.srm")));
		ps1_progress_clear();
		bbp_session_end();
	}
	bbm_set_legacy_choice_handler(NULL, NULL);
	assert(!questions);   /* the folders are no change of the old copy */
	printf("ps1-move-setup: PlayStation, Game Boy Advance, Backups, .bb-fence, gba, gb, nes in saves are no progress\n");
}

/* A 2-disc game played from disc 1 under 0.9.5 and swapped to disc 2 in the game: the owner record names only disc 1,
 * but disc 2's card (its own serial) is the game's progress too and moves with it. */
static void test_game_code_cards_stay(void)
{
	unsigned char disc[4096];
	for (int d = 1; d <= 2; d++) {
		memset(disc, 0x40 + d, sizeof disc);
		memcpy(disc, d == 1 ? "SERIAL=BBPS92001" : "SERIAL=BBPS92002", 16);
		char bin[96], cue[96], text[160];
		snprintf(bin, sizeof bin, "sdmc:/roms/Mike (Disc %d).bin", d);
		snprintf(cue, sizeof cue, "sdmc:/roms/Mike (Disc %d).cue", d);
		write_file(bin, disc, sizeof disc);
		int n = snprintf(text, sizeof text, "FILE \"Mike (Disc %d).bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n", d);
		write_file(cue, text, (size_t)n);
	}
	const char *rec = "# BreadBox: the game these saves belong to\nversion=1\nsize=4096\nfirst=BBPS92001\nserial=BBPS92001\ndisc=/roms/mike (disc 1).bin\n";
	write_file(BBP_SAVES_DIR "/Mike (Disc 1).id", rec, strlen(rec));
	put_card(BBP_SAVES_DIR "/Mike (Disc 1).srm", 60, 131072);
	put_card(BBP_SAVES_DIR "/BBPS-92001_1.mcd", 61, 131072);
	put_card(BBP_SAVES_DIR "/BBPS-92002_1.mcd", 62, 131072);   /* made by a disc swap: in no owner record */
	const char *path = "sdmc:/roms/Mike (Disc 1).cue";
	ps1_plan_scope(true);
	bb_move_plan plan;
	assert(ps1_plan_path(path, &plan) && plan.files == 1);   /* the game's own card only */
	assert(ps1_move_path(path) == 0);
	ps1_plan_scope(false);
	char folder[512], card[600];
	assert(ps1_route_for_save(path, "Mike (Disc 1)", folder, sizeof folder) == BBP_ROUTE_NEW);
	/* Game Code cards are named after a disc's serial: every image of that disc opens them, so they are no game's and
	 * stay at their 0.9.5 paths, copied nowhere */
	for (int d = 1; d <= 2; d++) {
		snprintf(card, sizeof card, "%s/Slot 1/BBPS-9200%d_1.mcd", folder, d);
		assert(access(card, F_OK) != 0);
	}
	assert(same(BBP_SAVES_DIR "/BBPS-92001_1.mcd", find(BBP_SAVES_DIR "/BBPS-92001_1.mcd")));
	assert(same(BBP_SAVES_DIR "/BBPS-92002_1.mcd", find(BBP_SAVES_DIR "/BBPS-92002_1.mcd")));
	/* Starting from disc 2 later finds nothing changed: no question. */
	bbm_set_legacy_choice_handler(hold_answer, NULL);
	questions = 0;
	assert(ps1_launch_progress_for_save("sdmc:/roms/Mike (Disc 2).cue", "Mike (Disc 1)") == BBP_ROUTE_NEW);
	ps1_progress_clear();
	bbp_session_end();
	bbm_set_legacy_choice_handler(NULL, NULL);
	assert(!questions);
	printf("ps1-move-setup: Game Code cards (a disc swap's too) stay at their 0.9.5 paths; starting disc 2 asks nothing\n");
}

/* A game's first move needs every disc of the game identified, counted as the
 * core and the library count them, or no card is left that could belong to a disc we cannot read. Otherwise it waits
 * on the 0.9.5 layout and is tried again. */
static void write_disc(const char *stem_path, const char *serial)
{
	unsigned char disc[4096];
	memset(disc, 0x33, sizeof disc);
	if (serial) memcpy(disc, serial, 16);
	char bin[320], cue[320], text[400];
	snprintf(bin, sizeof bin, "%s.bin", stem_path);
	snprintf(cue, sizeof cue, "%s.cue", stem_path);
	write_file(bin, disc, sizeof disc);
	const char *leaf = strrchr(stem_path, '/') + 1;
	int n = snprintf(text, sizeof text, "FILE \"%s.bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n", leaf);
	write_file(cue, text, (size_t)n);
}

static void old_game(const char *save, const char *serial, unsigned seed)
{
	char p[320], rec[400];
	int n = snprintf(rec, sizeof rec, "# BreadBox: the game these saves belong to\nversion=1\nsize=4096\nfirst=%s\nserial=%s\n"
		"disc=/roms/x.bin\n", serial, serial);
	snprintf(p, sizeof p, BBP_SAVES_DIR "/%s.id", save);
	write_file(p, rec, (size_t)n);
	snprintf(p, sizeof p, BBP_SAVES_DIR "/%s.srm", save);
	put_card(p, seed, 131072);
}

static void assert_moves(const char *path)
{
	ps1_plan_scope(true);
	bb_move_plan plan;
	assert(ps1_plan_path(path, &plan) && plan.files > 0);
	assert(ps1_move_path(path) == 0);
	ps1_plan_scope(false);
}

/* A Japanese or accented file name of another game never holds or refuses a
 * game, before the upgrade or after a downgrade; such a game moves itself. Only a spelling of a game's own name that
 * FAT may fold together keeps that game on the 0.9.5 layout (never refused). */
static void test_non_ascii_names(void)
{
	/* Before the upgrade: an accented and a Japanese 0.9.5 save beside an ASCII one; all three move. */
	write_disc("sdmc:/roms/Uniform", "SERIAL=BBPS93201");
	write_disc("sdmc:/roms/Pok\xc3\xa9mon Stadium", "SERIAL=BBPS93202");
	write_disc("sdmc:/roms/\xe3\x83\x95\xe3\x82\xa1\xe3\x82\xa4\xe3\x83\x8a\xe3\x83\xab", "SERIAL=BBPS93203");
	old_game("Uniform", "BBPS93201", 84);
	old_game("Pok\xc3\xa9mon Stadium", "BBPS93202", 85);
	old_game("\xe3\x83\x95\xe3\x82\xa1\xe3\x82\xa4\xe3\x83\x8a\xe3\x83\xab", "BBPS93203", 86);
	assert_moves("sdmc:/roms/Uniform.cue");
	assert_moves("sdmc:/roms/Pok\xc3\xa9mon Stadium.cue");
	assert_moves("sdmc:/roms/\xe3\x83\x95\xe3\x82\xa1\xe3\x82\xa4\xe3\x83\x8a\xe3\x83\xab.cue");
	char folder[512], card[700];
	assert(ps1_route_for_save("sdmc:/roms/Pok\xc3\xa9mon Stadium.cue", "Pok\xc3\xa9mon Stadium", folder, sizeof folder) ==
		BBP_ROUTE_NEW);
	snprintf(card, sizeof card, "%s/Slot 1/Memory card 1.mcr", folder);
	assert(same(card, find(BBP_SAVES_DIR "/Pok\xc3\xa9mon Stadium.srm")));

	/* After a downgrade: 0.9.5 played another Japanese-named game; the moved games still start, asking nothing. */
	write_disc("sdmc:/roms/\xe3\x83\x89\xe3\x83\xa9\xe3\x82\xaf\xe3\x82\xa8", "SERIAL=BBPS93204");
	old_game("\xe3\x83\x89\xe3\x83\xa9\xe3\x82\xaf\xe3\x82\xa8", "BBPS93204", 87);
	bbm_set_legacy_choice_handler(hold_answer, NULL);
	questions = 0;
	assert(ps1_launch_progress_for_save("sdmc:/roms/Uniform.cue", "Uniform") == BBP_ROUTE_NEW);
	ps1_progress_clear();
	bbp_session_end();
	assert(ps1_launch_progress_for_save("sdmc:/roms/Pok\xc3\xa9mon Stadium.cue", "Pok\xc3\xa9mon Stadium") == BBP_ROUTE_NEW);
	ps1_progress_clear();
	bbp_session_end();
	/* two unrelated all-Japanese keys: the other one's files are no spelling of this game's */
	assert(ps1_launch_progress_for_save("sdmc:/roms/\xe3\x83\x95\xe3\x82\xa1\xe3\x82\xa4\xe3\x83\x8a\xe3\x83\xab.cue",
		"\xe3\x83\x95\xe3\x82\xa1\xe3\x82\xa4\xe3\x83\x8a\xe3\x83\xab") == BBP_ROUTE_NEW);
	ps1_progress_clear();
	bbp_session_end();
	bbm_set_legacy_choice_handler(NULL, NULL);
	assert(!questions);
	assert(ps1_route_for_save("sdmc:/roms/Uniform.cue", "Uniform", folder, sizeof folder) == BBP_ROUTE_NEW);

	/* Names compare as the card lists them, ASCII letters without case, nothing else folded: beside
	 * "\xc3\x89t\xc3\xa9" a file "\xc3\x89T\xc3\x89" is another name on a case-sensitive card (the game moves its own
	 * file) and the same file on FAT. */
	write_disc("sdmc:/roms/\xc3\x89t\xc3\xa9", "SERIAL=BBPS93205");
	old_game("\xc3\x89t\xc3\xa9", "BBPS93205", 88);
	put_card(BBP_SAVES_DIR "/\xc3\x89T\xc3\x89.srm", 89, 131072);
	struct stat a, b;
	assert(!stat(BBP_SAVES_DIR "/\xc3\x89t\xc3\xa9.srm", &a) && !stat(BBP_SAVES_DIR "/\xc3\x89T\xc3\x89.srm", &b));
	assert_moves("sdmc:/roms/\xc3\x89t\xc3\xa9.cue");
	assert(ps1_route_for_save("sdmc:/roms/\xc3\x89t\xc3\xa9.cue", "\xc3\x89t\xc3\xa9", folder, sizeof folder) == BBP_ROUTE_NEW);
	snprintf(card, sizeof card, "%s/Slot 1/Memory card 1.mcr", folder);
	assert(same(card, find(a.st_ino == b.st_ino ? BBP_SAVES_DIR "/\xc3\x89T\xc3\x89.srm" : BBP_SAVES_DIR "/\xc3\x89t\xc3\xa9.srm")));
	printf("ps1-move-setup: Japanese and accented names move and never hold another game, two Japanese keys included "
		"(before the upgrade and after a downgrade)%s\n", a.st_ino == b.st_ino ? "; one file under two spellings here" : "");
}

/* Names near the limit: the longest Japanese save name game.id holds whole ("ps1:" + the name in
 * BBG_STRONG_MAX bytes; at most 81 characters, whose longest sidecar ".sta.thm.bak" is 255 bytes, the most a host
 * card holds) moves with every sidecar and its receipt reads back; one character more is never moved and the game
 * starts on its 0.9.5 files. */
static void test_near_limit_names(void)
{
	char key[300] = "", p[400], folder[512], want[700];
	int chars = (BBG_STRONG_MAX - 4) / 3 < 81 ? (BBG_STRONG_MAX - 4) / 3 : 81;
	for (int i = 0; i < chars; i++) strcat(key, "\xe3\x83\x95");
	char disc[320];
	snprintf(disc, sizeof disc, "sdmc:/roms/%s", key);
	write_disc(disc, "SERIAL=BBPS93401");
	old_game(key, "BBPS93401", 91);
	static const char *const sides[] = {".srm.bak", ".sta", ".sta.thm", ".sta.thm.bak", ".st0", ".st0.thm"};
	for (unsigned i = 0; i < sizeof sides / sizeof *sides; i++) {
		snprintf(p, sizeof p, "%s/%s%s", i ? BBP_STATES_DIR : BBP_SAVES_DIR, key, sides[i]);
		if (i) put(p, 3000 + i, 92 + i); else put_card(p, 92, 131072);
	}
	snprintf(p, sizeof p, "%s/%s.codes", BBP_CHEATS_DIR, key); put(p, 40, 99);
	snprintf(p, sizeof p, "%s/%s/00000001-card-1700000001.srm", BBP_BACKUPS_DIR, key); put_card(p, 100, 131072);
	snprintf(p, sizeof p, "sdmc:/roms/%s.cue", key);
	assert_moves(p);
	assert(ps1_route_for_save(p, key, folder, sizeof folder) == BBP_ROUTE_NEW);   /* its receipt reads back */
	static const char *const moved[][2] = {
		{BBP_SAVES_DIR, ".srm"}, {BBP_SAVES_DIR, ".srm.bak"}, {BBP_STATES_DIR, ".sta"}, {BBP_STATES_DIR, ".sta.thm"},
		{BBP_STATES_DIR, ".sta.thm.bak"}, {BBP_STATES_DIR, ".st0"}, {BBP_STATES_DIR, ".st0.thm"}, {BBP_CHEATS_DIR, ".codes"}};
	static const char *const into[] = {"Slot 1/Memory card 1.mcr", "Slot 1/Memory card 1.mcr.bak", "Slot 1/Continue.state",
		"Slot 1/Continue.state.thm", "Slot 1/Continue.state.thm.bak", "Slot 1/Postcard 1.state", "Slot 1/Postcard 1.state.thm",
		"Slot 1/Cheats on.ini"};
	for (unsigned i = 0; i < sizeof into / sizeof *into; i++) {
		snprintf(p, sizeof p, "%s/%s%s", moved[i][0], key, moved[i][1]);
		snprintf(want, sizeof want, "%s/%s", folder, into[i]);
		if (!same(want, find(p))) { fprintf(stderr, "near-limit: %s not carried\n", into[i]); assert(0); }
	}

	/* one character more than game.id holds (FAT takes the name, a host card may not) */
	char longer[600] = "";
	for (int i = 0; i <= (BBG_STRONG_MAX - 4) / 3 && i < 180; i++) strcat(longer, "\xe3\x83\x89");
	write_disc("sdmc:/roms/Longname", "SERIAL=BBPS93402");
	bbm_set_legacy_choice_handler(hold_answer, NULL);
	questions = 0;
	assert(ps1_launch_progress_for_save("sdmc:/roms/Longname.cue", longer) == BBP_ROUTE_LEGACY);
	assert(!ps1_progress_active_dir() && !questions);
	ps1_progress_clear();
	bbp_session_end();
	bbm_set_legacy_choice_handler(NULL, NULL);
	printf("ps1-move-setup: a %zu-byte Japanese name moves with every sidecar; one character more stays on the 0.9.5 "
		"layout and plays\n", strlen(key));
}

/* ---- a game's folder is owned by its released save name ---------------------------- */

static char *folder_now(char *out, size_t cap)
{
	snprintf(out, cap, "%s", ps1_progress_active_dir() ? ps1_progress_active_dir() : "");
	ps1_progress_clear();
	bbp_session_end();
	return out;
}

static bool exists(const char *path)
{
	return !access(path, F_OK);
}

static bool files_equal(const char *a, const char *b)
{
	FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
	bool equal = fa && fb;
	for (int ca = 0, cb = 0; equal && (ca = fgetc(fa)) == (cb = fgetc(fb)) && ca != EOF;)
		;
	equal = equal && feof(fa) && feof(fb);
	if (fa) fclose(fa);
	if (fb) fclose(fb);
	return equal;
}

/* The folder a start of path binds, after the 0.9.5 lookup (saveid.c, run for real) names it: its game.id is
 * "ps1:" + that name, and its card is that name's 0.9.5 card when there was one. */
static void start_lands(const char *path, const char *base, char *name, size_t name_cap, char *folder, size_t cap)
{
	assert(real_begin_name(path, base, name, name_cap));
	assert(ps1_launch_progress_for_save(path, name) == BBP_ROUTE_NEW);
	folder_now(folder, cap);
	char owner[600], want[600], card[700], old[600];
	assert(bbp_progress_owner_path(owner, sizeof owner, folder, "") < (int)sizeof owner);
	int n = snprintf(want, sizeof want, "ps1:%s", name);
	FILE *f = fopen(owner, "rb");
	char got[600];
	size_t g = f ? fread(got, 1, sizeof got, f) : 0;
	assert(f && !fclose(f) && g == (size_t)n && !memcmp(got, want, g));
	snprintf(old, sizeof old, BBP_SAVES_DIR "/%s.srm", name);
	snprintf(card, sizeof card, "%s/Slot 1/Memory card 1.mcr", folder);
	assert(!find(old) || same(card, find(old)));
}

/* Every disc of a playlist (an absolute, a relative and a "../" entry), and
 * every disc of a numbered set in two folders, lands in the folder its 0.9.5 save name gives, whichever way it is
 * started (the Collection's row, the folder browser, Setup). */
static void test_folder_is_the_save_name(void)
{
	char name[512], first[512], folder[512];
	write_disc("sdmc:/roms/z1/Zulu A", "SERIAL=BBPS96001");
	write_disc("sdmc:/roms/pl/Zulu B", "SERIAL=BBPS96002");
	write_disc("sdmc:/roms/z3/Zulu C", "SERIAL=BBPS96003");
	write_file("sdmc:/roms/pl/Zulu.m3u", "/roms/z1/Zulu A.cue\nZulu B.cue\n../z3/Zulu C.cue\n", 49);
	const char *zulu[] = {"sdmc:/roms/pl/Zulu.m3u"};
	fake_library_add("Zulu", zulu, 1);
	old_game("Zulu", "BBPS96001", 200);
	start_lands(zulu[0], "Zulu", name, sizeof name, first, sizeof first);   /* the Collection's row */
	assert(!strcmp(name, "Zulu"));
	start_lands("sdmc:/roms/z1/Zulu A.cue", NULL, name, sizeof name, folder, sizeof folder);   /* absolute entry */
	assert(!strcmp(name, "Zulu") && !strcmp(folder, first));
	start_lands("sdmc:/roms/pl/Zulu B.cue", NULL, name, sizeof name, folder, sizeof folder);   /* relative entry */
	assert(!strcmp(name, "Zulu") && !strcmp(folder, first));
	start_lands("sdmc:/roms/z3/Zulu C.cue", NULL, name, sizeof name, folder, sizeof folder);   /* "../" entry */
	bool dotdot_joins = !strcmp(name, "Zulu");
	assert(dotdot_joins ? !strcmp(folder, first) : strcmp(folder, first) != 0);   /* whatever 0.9.5 named it */

	/* a numbered set in two folders: a library row's later disc is its game's; one outside the library is named by the
	 * file beside it, as 0.9.5 names it (disc 1 beside it, else its own name) */
	write_disc("sdmc:/roms/n1/November (Disc 1)", "SERIAL=BBPS96101");
	write_disc("sdmc:/roms/n2/November (Disc 2)", "SERIAL=BBPS96102");
	const char *november[] = {"sdmc:/roms/n1/November (Disc 1).cue", "sdmc:/roms/n2/November (Disc 2).cue"};
	fake_library_add("November (Disc 1)", november, 2);
	old_game("November (Disc 1)", "BBPS96101", 201);
	assert_moves(november[1]);                                   /* Setup, from the row's second disc */
	start_lands(november[1], NULL, name, sizeof name, first, sizeof first);
	assert(!strcmp(name, "November (Disc 1)"));
	start_lands(november[0], "November (Disc 1)", name, sizeof name, folder, sizeof folder);
	assert(!strcmp(folder, first));
	write_disc("sdmc:/roms/o1/Oscar (Disc 1)", "SERIAL=BBPS96201");
	write_disc("sdmc:/roms/o2/Oscar (Disc 2)", "SERIAL=BBPS96202");
	write_disc("sdmc:/roms/o2/Papa (Disc 1)", "SERIAL=BBPS96301");
	write_disc("sdmc:/roms/o2/Papa (Disc 2)", "SERIAL=BBPS96302");
	old_game("Oscar (Disc 1)", "BBPS96201", 202);
	old_game("Oscar (Disc 2)", "BBPS96202", 203);
	old_game("Papa (Disc 1)", "BBPS96301", 204);
	start_lands("sdmc:/roms/o2/Oscar (Disc 2).cue", NULL, name, sizeof name, first, sizeof first);
	assert(!strcmp(name, "Oscar (Disc 2)"));                     /* no disc 1 beside it: its own name */
	start_lands("sdmc:/roms/o1/Oscar (Disc 1).cue", NULL, name, sizeof name, folder, sizeof folder);
	assert(!strcmp(name, "Oscar (Disc 1)") && strcmp(folder, first));   /* two names, two folders, each its own card */
	start_lands("sdmc:/roms/o2/Papa (Disc 2).cue", NULL, name, sizeof name, first, sizeof first);
	assert(!strcmp(name, "Papa (Disc 1)"));                      /* disc 1 beside it */
	start_lands("sdmc:/roms/o2/Papa (Disc 1).cue", NULL, name, sizeof name, folder, sizeof folder);
	assert(!strcmp(folder, first));
	fake_library_clear();
	printf("ps1-move-setup: playlist discs (absolute, relative%s) and numbered sets in two folders land in their "
		"0.9.5 save name's folder; two names, two folders\n", dotdot_joins ? ", \"../\"" : "; \"../\" is its own name, as in 0.9.5");
}

/* Two images with one file name and one size in two folders are two games for
 * 0.9.5 once their serials are read (saveid gives the second its own name at the confirm). With the real saveid.c: the
 * second game's preview opens the first game's folder (0.9.5's name before loading); its confirmed name decides and its
 * own folder plays, every start; the first game keeps its folder and card. Setup and the game's options wait for a
 * name that is only known after loading. */
void config_game_begin(const char *game) { (void)game; }
bool cards_question(void) { return true; }
void ui_confirm_ok(const char *title, const char *message, bool show_game) { (void)title; (void)message; (void)show_game; }
void dev_game_ended(bool ok) { (void)ok; }

/* run_game's order, with the real saveid.c: begin, settings, (load), confirm, settings again, card question, end. */
static bool real_launch(const char *disc, const char *serial, char *name, size_t cap, char *folder, size_t fcap)
{
	bool created;
	ps1_launch_saveid_begin(disc, NULL, name, cap);
	ps1_launch_settings(name);
	if (ps1_launch_saveid_confirm(serial, name, cap, &created) || saveid_provisional)
		ps1_launch_settings(name);
	bool started = ps1_launch_cards_question() && !saveid_unreadable;
	snprintf(folder, fcap, "%s", ps1_progress_active_dir() ? ps1_progress_active_dir() : "");
	ps1_launch_ended(started);
	bbp_session_end();
	return started;
}

static void test_same_file_name_two_games(void)
{
	char name[512], first[512], second[512], again[512], card[600];
	write_disc("sdmc:/roms/fa/Foxy", "SERIAL=BBPS97001");
	write_disc("sdmc:/roms/fb/Foxy", "SERIAL=BBPS97002");   /* the same size, another game */
	assert(real_save_name("sdmc:/roms/fa/Foxy.cue", NULL, "BBPS97001", name, sizeof name) && !strcmp(name, "Foxy"));
	put_card(BBP_SAVES_DIR "/Foxy.srm", 210, 131072);           /* 0.9.5 played the first one */
	assert(real_launch("sdmc:/roms/fa/Foxy.cue", "BBPS97001", name, sizeof name, first, sizeof first) && first[0]);
	snprintf(card, sizeof card, "%s/Slot 1/Memory card 1.mcr", first);
	assert(same(card, find(BBP_SAVES_DIR "/Foxy.srm")));
	for (int round = 0; round < 2; round++) {
		assert(real_launch("sdmc:/roms/fb/Foxy.cue", "BBPS97002", name, sizeof name, again, sizeof again));
		assert(strcmp(name, "Foxy") && !strncmp(name, "Foxy [", 6) && again[0] && strcmp(again, first));
		if (!round) snprintf(second, sizeof second, "%s", again);
		assert(!strcmp(again, second));
		assert(same(card, find(BBP_SAVES_DIR "/Foxy.srm")));   /* the first game's card untouched */
	}
	assert(real_launch("sdmc:/roms/fa/Foxy.cue", "BBPS97001", name, sizeof name, again, sizeof again));
	assert(!strcmp(name, "Foxy") && !strcmp(again, first));
	/* The first game's own start: its name before loading is shared too, so no folder is looked at before the serial
	 * (its preview takes the 0.9.5 settings, as 0.9.5 does); settings that differ there never end the start again */
	char settings[600];
	snprintf(settings, sizeof settings, "%s/Settings.ini", first);
	write_file(settings, "smooth=0\n", 9);   /* changed in 0.9.6: the folder's settings differ from the 0.9.5 ones */
	for (int round = 0; round < 2; round++) {
		assert(real_launch("sdmc:/roms/fa/Foxy.cue", "BBPS97001", name, sizeof name, again, sizeof again));
		assert(!strcmp(name, "Foxy") && !strcmp(again, first));
	}
	/* Setup and the game's options: either file's name before loading may be the other game's */
	bb_move_plan plan;
	ps1_plan_scope(true);
	assert(!ps1_plan_path("sdmc:/roms/fb/Foxy.cue", &plan) && !plan.files);
	ps1_plan_scope(false);
	assert(ps1_move_path("sdmc:/roms/fb/Foxy.cue") == 2);
	assert(ps1_earlier_saves("sdmc:/roms/fb/Foxy.cue") == BBP_EARLIER_BUSY);   /* "not ready" */
	printf("ps1-move-setup: two games with one file name and size: the confirmed name plays its own folder every "
		"start; Setup and Options wait for it\n");
}

/* A same-name pair where the original is slot-managed (Slot 2 Active) and the other game has its own name:
 * the launch's look sees every owner the file can be, the route binds only the one the serial confirms,
 * with its own slot and generation; Home's shown slot still refuses a mismatch; another owner's slot is never bound. */
extern bool bbp_host_launch_moves;
static void put32le(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)v, p[1] = (unsigned char)(v >> 8), p[2] = (unsigned char)(v >> 16), p[3] = (unsigned char)(v >> 24);
}

/* Slots.ini and the slot owner records as the slot engine writes them, for owner record `strong` */
static void make_slots(const char *folder, const char *strong, const uint32_t gen[3], uint32_t last, unsigned active)
{
	unsigned char w[WIRE_BYTES];
	char path[700];
	size_t sl = strlen(strong);
	memset(w, 0, sizeof w);
	memcpy(w, "BBSLOTS3", 8);
	put32le(w + 8, 1);
	put32le(w + 12, last);
	w[16] = (unsigned char)sl;
	memcpy(w + 17, strong, sl);
	for (unsigned i = 0; i < 3; i++)
		put32le(w + HEADER_BYTES + i * RECORD_BYTES, gen[i]);
	put32le(w + WIRE_ACTIVE, active);
	uint32_t crc;
	uint64_t fnv;
	bbg_hash_mem(w, WIRE_BYTES - 4, &crc, &fnv);
	put32le(w + WIRE_BYTES - 4, crc);
	snprintf(path, sizeof path, "%s/" BBP_SLOT_MANIFEST_NAME, folder);
	write_file(path, w, sizeof w);
	for (unsigned i = 1; i < 3; i++) {
		if (!gen[i]) continue;
		unsigned char rec[4 + 64];
		put32le(rec, gen[i]);
		memcpy(rec + 4, strong, sl);
		snprintf(path, sizeof path, "%s/Slot %u/" BB_SLOT_OWNER, folder, i + 1);
		write_file(path, rec, 4 + sl);
	}
	snprintf(path, sizeof path, "%s/" BBP_SLOT_MANAGED, folder);
	write_file(path, "1", 1);
}

/* The pre-launch look (bb_slot_overlay.c bb_save_slots_prelaunch): the system's owner route, BB_SLOT_PLAY read only. */
typedef struct { unsigned want; int answer; unsigned looks; } prelaunch_ctx;
static int prelaunch_job(const bbg_game *owner, const bbp_game *game, void *context)
{
	prelaunch_ctx *c = context;
	unsigned number = c->want;
	uint32_t generation = 0;
	bb_slot_manifest m;
	bbg_result r = bb_slot_read(owner, &number, &generation, &m);
	c->looks++;
	c->answer = bbp_launch_verified(game->progress_dir, r, number, generation);
	return 1;
}

/* One start of path with request `slot`: 1 started (its Continue path in cont), 0 refused at the confirm, else the
 * look's refusal. */
static int slot_start(const char *path, const char *serial, unsigned slot, char *name, char *cont, unsigned *looks)
{
	bbp_launch_begin(slot);
	prelaunch_ctx c = {.want = slot & BBP_LAUNCH_SHOWN ? 0 : slot & 0xFu};
	(void)bbp_visit_owner(ps1_earlier_saves, path, prelaunch_job, &c, false);
	if (looks) *looks = c.looks;
	if (c.answer) {
		bbp_launch_end();
		return c.answer;
	}
	bool created;
	ps1_launch_saveid_begin(path, NULL, name, 512);
	ps1_launch_settings(name);
	if (ps1_launch_saveid_confirm(serial, name, 512, &created) || saveid_provisional)
		ps1_launch_settings(name);
	bool started = ps1_launch_cards_question() && !saveid_unreadable;
	cont[0] = 0;
	if (started)
		assert(ps1_route_progress(cont, 600, BBP_STATES_DIR, name, BBP_LOOSE_AUTO_EXT) > 0);
	ps1_launch_ended(started);
	bbp_session_end();
	bbp_launch_end();
	return started ? 1 : 0;
}

/* A 0.9.5 card with two same-sized owner records. Even one disc in the catalog can have two
 * histories. A distinct alias needs the serial from the core. An identical record for the same serial cannot win. */
static void crash_record(const char *suffix, const char *serial)
{
	char path[256], rec[256];
	int n = snprintf(rec, sizeof rec, "# PSX3D: the game these saves belong to\nversion=1\nsize=632083536\n"
		"first=%s\nserial=%s\ndisc=/roms/psx/crash bandicoot (usa)/crash bandicoot (usa).bin\n", serial, serial);
	assert(n == 161);
	snprintf(path, sizeof path, BBP_SAVES_DIR "/" CRASH_KEY "%s.id", suffix);
	write_file(path, rec, n);
}

static void seed_upgrade(const char *key, bool alias)
{
	static const struct { const char *path; unsigned size; } files095[] = {
		{"saves/%s.srm", 131072},
		{"saves/%s.srm.bak", 131072},
		{"states/%s.st1", 4456448},
		{"states/%s.st2", 4456448},
		{"states/%s.st9", 4456448},
		{"states/%s.st8", 4456448},
		{"states/%s.st6", 4456448},
		{"states/%s.sta", 4456448},
		{"states/%s.st0", 4456448},
		{"states/%s.st9.thm", 98316},
		{"states/%s.st5", 4456448},
		{"states/%s [SCUS94900].st9", 4456448},
		{"states/%s.st7", 4456448},
		{"states/%s [SCUS94900].st9.thm", 98316},
		{"states/%s.st0.thm", 98316},
		{"states/%s.sta.bak", 4456448},
		{"states/%s.sta.thm", 98316},
		{"states/%s.sta.thm.bak", 98316},
		{"states/%s.st3", 4456448},
		{"states/%s.st3.thm", 98316},
		{"backups/%s/00000001-exit-1792695565.sta", 4456448},
		{"backups/%s/00000001-exit-1792695565.sta.thm", 98316},
		{"backups/%s/00000002-exit-1794310963.sta", 4456448},
		{"backups/%s/00000002-exit-1794310963.sta.thm", 98316},
		{"backups/%s/00000085-day-1795961951.srm", 131072},
		{"backups/%s/00000004-day-1795757617.srm", 131072},
		{"backups/%s/00000071-day-1795829461.srm", 131072},
		{"backups/%s/00000148-session-1796927429.srm", 131072},
		{"backups/%s/00000098-day-1796298216.srm", 131072},
		{"backups/%s/00000117-day-1796392792.srm", 131072},
		{"backups/%s/00000136-day-1796912964.srm", 131072},
	};
	for (unsigned i = 0; i < sizeof files095 / sizeof *files095; ++i) {
		char path[320], rel[240];
		if (!alias && strstr(files095[i].path, " [")) continue;
		snprintf(rel, sizeof rel, files095[i].path, key);
		snprintf(path, sizeof path, BBP_ROOT "/%s", rel);
		if (strstr(rel, ".srm")) put_card(path, i + 1, files095[i].size);
		else put(path, files095[i].size, i + 1);
	}
}

static void test_upgrade_alias(void)
{
	char name[512], cont[600], folder[512], card[600];
	unsigned start = nfiles;
	write_disc(CRASH_DISC, NULL);
	crash_record("", "SCUS94900");
	crash_record(" [SCUS94900]", "SCUS94901");
	seed_upgrade(CRASH_KEY, true);
	write_disc("sdmc:/roms/After", NULL);
	seed_upgrade("After", false);
	strcpy(paths[0], CRASH_DISC ".cue");
	strcpy(paths[1], "sdmc:/roms/After.cue");
	assert(real_begin_name(paths[0], NULL, name, sizeof name) && !strcmp(name, CRASH_KEY));
	assert(ps1_name_ambiguous(name));
	bbm_progress_store store;
	bbm_progress_init(&store);
	bbm_plan_batch batch = {.count = 2, .plan = plan_item, .move = move_item};
	bbm_totals totals = bbm_move_all_planned(&store, &batch);
	ps1_plan_scope(false);
	bbm_progress progress;
	assert(bbm_progress_read(&store, &progress) && progress.phase == BBM_PHASE_FAILED);
	assert(totals.plan_failed == 1 && totals.moved == 1 && !totals.failed);
	assert(progress.files_done == 29 && progress.files_total == 29);
	assert(io.slot_makes == 1 && io.writes < 300 && io.reads < 2300);
	assert(io.in >= 2 * 59800000ull && io.out >= 59800000ull && io.sync >= 29);
	assert(ps1_route_for_save(paths[1], "After", folder, sizeof folder) == BBP_ROUTE_NEW);
	assert(ps1_route_for_save(paths[0], CRASH_KEY, folder, sizeof folder) == BBP_ROUTE_LEGACY);
	bbp_host_launch_moves = false;
	unsigned looks;
	assert(slot_start(paths[0], "SCUS94900", 0, name, cont, &looks) == 1 && !looks);
	assert(!strcmp(name, CRASH_KEY) && !strcmp(cont, BBP_STATES_DIR "/" CRASH_KEY ".sta"));
	assert(ps1_route_progress(card, sizeof card, BBP_SAVES_DIR, name, ".srm") > 0);
	assert(!strcmp(card, BBP_SAVES_DIR "/" CRASH_KEY ".srm") && same(card, find(card)) && same(cont, find(cont)));
	assert(slot_start(paths[0], "SCUS94900", BBP_LAUNCH_CARD | 1, name, cont, &looks) == 1 && !looks);
	assert(!strcmp(cont, BBP_STATES_DIR "/" CRASH_KEY ".sta"));
	/* Same lengths, different base owner. The alias owns a postcard but no card or Continue. */
	crash_record("", "SCUS94901");
	bb_move_plan plan;
	assert(!ps1_plan_path(paths[0], &plan));   /* identical bytes but not the serial in the tag */
	crash_record(" [SCUS94900]", "SCUS94900");
	assert(!ps1_plan_path(paths[0], &plan));
	assert(slot_start(paths[0], "SCUS94900", 0, name, cont, &looks) == 1 && !looks);
	assert(!strcmp(name, CRASH_KEY " [SCUS94900]") && !strcmp(cont, BBP_STATES_DIR "/" CRASH_KEY " [SCUS94900].sta"));
	assert(access(cont, F_OK) && errno == ENOENT);
	/* The actual two records are identical. The launch would take the base, never the alias.
	 * The earlier slot 9 under the alias is a separate file and must not replace the base's. */
	crash_record("", "SCUS94900");
	assert(real_begin_name(paths[0], NULL, name, sizeof name) && !ps1_name_ambiguous(name));
	batch.count = 1;
	bbm_progress_init(&store);
	totals = bbm_move_all_planned(&store, &batch);
	ps1_plan_scope(false);
	assert(bbm_progress_read(&store, &progress) && progress.phase == BBM_PHASE_DONE);
	assert(!totals.plan_failed && totals.moved == 1 && !totals.failed);
	assert(progress.files_done == 29 && progress.files_total == 29);
	assert(ps1_plan_path(paths[0], &plan) && plan.files == 29 && plan.receipted == 29);
	assert(ps1_earlier_saves(paths[0]) != BBP_EARLIER_BUSY);
	assert(ps1_settled_route_for_save(paths[0], CRASH_KEY, folder, sizeof folder) == BBP_ROUTE_NEW);
	snprintf(card, sizeof card, "%s/Slot 1/Memory card 1.mcr", folder);
	assert(same(card, find(BBP_SAVES_DIR "/" CRASH_KEY ".srm")));
	snprintf(card, sizeof card, "%s/Slot 1/Postcard 10.state", folder);
	assert(same(card, find(BBP_STATES_DIR "/" CRASH_KEY ".st9")));
	assert(!same(card, find(BBP_STATES_DIR "/" CRASH_KEY " [SCUS94900].st9")));
	assert(slot_start(paths[0], "SCUS94900", BBP_LAUNCH_CARD | 1, name, cont, &looks) == 1);
	snprintf(card, sizeof card, "%s/Slot 1/Continue.state", folder);
	assert(!strcmp(cont, card) && same(cont, find(BBP_STATES_DIR "/" CRASH_KEY ".sta")));
	assert(slot_start(paths[0], "SCUS94900", 0, name, cont, &looks) == 1 && !strcmp(cont, card));
	/* An unfinished Start over in the old backup ring must block even a cached Setup move. */
	write_disc("sdmc:/roms/Waiting", NULL);
	write_file(BBP_BACKUPS_DIR "/Waiting/.start-over", "pending", 7);
	put_card(BBP_SAVES_DIR "/Waiting.srm", 57, 131072);
	ps1_plan_scope(true);
	assert(ps1_plan_path("sdmc:/roms/Waiting.cue", &plan) && plan.files == 1);
	ps1_plan_scope(false);
	assert(ps1_move_path("sdmc:/roms/Waiting.cue") == BBM_ONE_DEFERRED);
	assert(ps1_route_for_save("sdmc:/roms/Waiting.cue", "Waiting", folder, sizeof folder) == BBP_ROUTE_LEGACY);
	bbp_host_launch_moves = true;
	for (unsigned i = start; i < nfiles; ++i) {
		assert(same(files[i].path, &files[i]));
		free(files[i].data);
	}
	nfiles = start;
	puts("ps1-move-setup: Crash duplicate serial plays the moved base, conflicting owners stay separate");
}

static void test_same_name_slot_owner(void)
{
	char name[512], a[512], b[512], cont[600], p[700];
	write_disc("sdmc:/roms/ga/Golfo", "SERIAL=BBPS97201");
	write_disc("sdmc:/roms/gb/Golfo", "SERIAL=BBPS97202");   /* the same size, another game */
	assert(real_save_name("sdmc:/roms/ga/Golfo.cue", NULL, "BBPS97201", name, sizeof name) && !strcmp(name, "Golfo"));
	put_card(BBP_SAVES_DIR "/Golfo.srm", 220, 131072);
	assert(real_launch("sdmc:/roms/ga/Golfo.cue", "BBPS97201", name, sizeof name, a, sizeof a) && a[0]);   /* moved */
	assert(real_launch("sdmc:/roms/gb/Golfo.cue", "BBPS97202", name, sizeof name, b, sizeof b) && b[0]);
	assert(!strncmp(name, "Golfo [", 7) && strcmp(a, b));
	char other[512];
	snprintf(other, sizeof other, "%s", name);
	/* the original made a second playthrough: Slot 2 (generation 5) is its Active slot; each slot its own bytes */
	static const uint32_t gen[3] = {1, 5, 0};
	make_slots(a, "ps1:Golfo", gen, 5, 2);
	snprintf(p, sizeof p, "%s/Slot 1/Continue.state", a); write_file(p, "A-SLOT-1", 8);
	snprintf(p, sizeof p, "%s/Slot 2/Continue.state", a); write_file(p, "A-SLOT-2", 8);
	snprintf(p, sizeof p, "%s/Slot 1/Continue.state", b); write_file(p, "B-SLOT-1", 8);
	bbp_host_launch_moves = false;
	unsigned looks;
	unsigned n;
	uint32_t g;
	/* the shortcut and the Collection (the Active slot), the card's Slot 2, Home's Continue showing Slot 2 */
	static const unsigned requests[] = {0, BBP_LAUNCH_CARD | 2, BBP_LAUNCH_SHOWN | 2};
	for (unsigned i = 0; i < sizeof requests / sizeof *requests; i++) {
		assert(slot_start("sdmc:/roms/ga/Golfo.cue", "BBPS97201", requests[i], name, cont, &looks) == 1);
		if (looks != 1 || strcmp(name, "Golfo")) fprintf(stderr, "same-name slots: request %u looks %u name %s\n", i, looks, name);
		/* both owners visited; only the original has slot records to look at (the other: no look, bbp_launch_skips_look) */
		assert(looks == 1 && !strcmp(name, "Golfo"));
		snprintf(p, sizeof p, "%s/Slot 2/Continue.state", a);
		assert(!strcmp(cont, p));
	}
	/* the other game: its own folder and Slot 1, never the original's Slot 2 */
	assert(slot_start("sdmc:/roms/gb/Golfo.cue", "BBPS97202", 0, name, cont, &looks) == 1);
	snprintf(p, sizeof p, "%s/Slot 1/Continue.state", b);
	assert(!strcmp(name, other) && !strcmp(cont, p));
	/* wrong owner: the card asks for Slot 2, which only the other game has; Home showed Slot 1 of a game whose Active is
	 * Slot 2: nothing starts, nothing bound */
	assert(slot_start("sdmc:/roms/gb/Golfo.cue", "BBPS97202", BBP_LAUNCH_CARD | 2, name, cont, &looks) == 0 && !cont[0]);
	assert(slot_start("sdmc:/roms/ga/Golfo.cue", "BBPS97201", BBP_LAUNCH_SHOWN | 1, name, cont, &looks) == 0 && !cont[0]);
	assert(!bbp_bound_playthrough(a, &n, &g) && !bbp_bound_playthrough(b, &n, &g));
	/* Home showed Slot 2 but the confirmed owner has only implicit Slot 1. */
	assert(slot_start("sdmc:/roms/gb/Golfo.cue", "BBPS97202", BBP_LAUNCH_SHOWN | 2, name, cont, &looks) == 0 && !cont[0]);
	assert(slot_start("sdmc:/roms/gb/Golfo.cue", "BBPS97202", BBP_LAUNCH_SHOWN | 1, name, cont, &looks) == 1);
	assert(!strcmp(cont, p));
	/* A different dump of the same disc changes size. Only the serial confirms the original owner. */
	assert(!truncate("sdmc:/roms/ga/Golfo.bin", 6144));
	snprintf(p, sizeof p, "%s/Settings.ini", a); write_file(p, "smooth=1\n", 9);
	snprintf(p, sizeof p, "%s/Slot 2/Continue.state", a);
	for (unsigned i = 0; i < sizeof requests / sizeof *requests; i++) {
		assert(slot_start("sdmc:/roms/ga/Golfo.cue", "BBPS97201", requests[i], name, cont, &looks) == 1);
		assert(looks == 1 && !strcmp(name, "Golfo") && !strcmp(cont, p));
	}
	/* each folder and slot kept its own bytes */
	snprintf(p, sizeof p, "%s/Slot 1/Continue.state", a); assert(same(p, &(file_t){.data = (unsigned char *)"A-SLOT-1", .size = 8}));
	snprintf(p, sizeof p, "%s/Slot 2/Continue.state", a); assert(same(p, &(file_t){.data = (unsigned char *)"A-SLOT-2", .size = 8}));
	snprintf(p, sizeof p, "%s/Slot 1/Continue.state", b); assert(same(p, &(file_t){.data = (unsigned char *)"B-SLOT-1", .size = 8}));
	bbp_host_launch_moves = true;
	printf("ps1-move-setup: same-name pair, the original slot-managed: the look sees both owners, the serial's owner plays "
		"its own slot (card, shortcut, Home); the other game its own; wrong owner and Home's other slot refused\n");
}

/* Many games of one generic file name in many folders (more than four owners): every owner is looked at, the fifth
 * one's own slot plays, its Slot 2 Active with its own bytes; the others play their own. */
static void test_many_same_name_owners(void)
{
	enum { GAMES = 6 };
	char disc[GAMES][64], cue[GAMES][80], serial[GAMES][16], names[GAMES][512], folders[GAMES][512];
	char name[512], cont[600], p[GAMES * 512 + 64], want[32];   /* the compiler sizes folders[i] as the whole table */
	for (unsigned i = 0; i < GAMES; i++) {
		snprintf(disc[i], sizeof disc[i], "sdmc:/roms/h%u/Hotel", i + 1);
		snprintf(cue[i], sizeof cue[i], "%.*s.cue", (int)sizeof disc[i] - 1, disc[i]);
		snprintf(serial[i], sizeof serial[i], "BBPS9740%u", i + 1);
		char tag[20];
		snprintf(tag, sizeof tag, "SERIAL=%s", serial[i]);
		write_disc(disc[i], tag);                                   /* one size: only the serial tells them apart */
		assert(real_save_name(cue[i], NULL, serial[i], names[i], sizeof names[i]));
		assert(real_launch(cue[i], serial[i], name, sizeof name, folders[i], sizeof folders[i]) && folders[i][0]);
		assert(!strcmp(name, names[i]) && (i ? !strncmp(name, "Hotel [", 7) : !strcmp(name, "Hotel")));
		snprintf(p, sizeof p, "%s/Slot 1/Continue.state", folders[i]);
		snprintf(want, sizeof want, "HOTEL-%u-SLOT-1", i + 1);
		write_file(p, want, strlen(want));
	}
	/* the fifth owner made a second playthrough: Slot 2 (generation 7) Active, its own bytes */
	static const uint32_t gen[3] = {1, 7, 0};
	char strong[600];
	snprintf(strong, sizeof strong, "ps1:%s", names[4]);
	make_slots(folders[4], strong, gen, 7, 2);
	snprintf(p, sizeof p, "%s/Slot 2/Continue.state", folders[4]);
	write_file(p, "HOTEL-5-SLOT-2", 14);
	bbp_host_launch_moves = false;
	static const unsigned requests[] = {0, BBP_LAUNCH_CARD | 2, BBP_LAUNCH_SHOWN | 2};
	for (unsigned r = 0; r < sizeof requests / sizeof *requests; r++) {
		assert(slot_start(cue[4], serial[4], requests[r], name, cont, NULL) == 1 && !strcmp(name, names[4]));
		snprintf(p, sizeof p, "%s/Slot 2/Continue.state", folders[4]);
		assert(!strcmp(cont, p));
	}
	for (unsigned i = 0; i < GAMES; i++) {   /* every other owner: its own folder and Slot 1 */
		if (i == 4) continue;
		assert(slot_start(cue[i], serial[i], 0, name, cont, NULL) == 1 && !strcmp(name, names[i]));
		snprintf(p, sizeof p, "%s/Slot 1/Continue.state", folders[i]);
		assert(!strcmp(cont, p));
	}
	/* the sixth owner never gets the fifth's Slot 2 */
	assert(slot_start(cue[5], serial[5], BBP_LAUNCH_CARD | 2, name, cont, NULL) == 0 && !cont[0]);
	for (unsigned i = 0; i < GAMES; i++) {
		snprintf(p, sizeof p, "%s/Slot 1/Continue.state", folders[i]);
		snprintf(want, sizeof want, "HOTEL-%u-SLOT-1", i + 1);
		assert(same(p, &(file_t){.data = (unsigned char *)want, .size = strlen(want)}));
	}
	snprintf(p, sizeof p, "%s/Slot 2/Continue.state", folders[4]);
	assert(same(p, &(file_t){.data = (unsigned char *)"HOTEL-5-SLOT-2", .size = 14}));
	bbp_host_launch_moves = true;
	printf("ps1-move-setup: %u games of one file name: each owner looked at, the fifth plays its own Slot 2, every other "
		"its own Slot 1, bytes kept\n", (unsigned)GAMES);
}

/* A fresh game after Setup's batch has finished: its first start writes its owner record (<name>.id) before the route,
 * which is no progress: the game gets its folder at that start, and keeps it (a launch never moves a game). */
extern bool bbp_host_launch_moves;
static void test_fresh_game_after_setup(void)
{
	char name[512], a[512], b[512];
	write_file(BBP_SETUP_MOVE_RECEIPT, "setup", 5);
	bbp_host_launch_moves = false;
	write_disc("sdmc:/roms/Yankee", "SERIAL=BBPS97101");
	assert(real_launch("sdmc:/roms/Yankee.cue", "BBPS97101", name, sizeof name, a, sizeof a));
	assert(!strcmp(name, "Yankee") && a[0] && exists(BBP_SAVES_DIR "/Yankee.id"));
	assert(real_launch("sdmc:/roms/Yankee.cue", "BBPS97101", name, sizeof name, b, sizeof b) && !strcmp(a, b));
	bb_move_plan plan;
	ps1_plan_scope(true);
	assert(ps1_plan_path("sdmc:/roms/Yankee.cue", &plan) && !plan.files);   /* nothing counted for Setup either */
	ps1_plan_scope(false);
	bbp_host_launch_moves = true;
	printf("ps1-move-setup: a fresh game after Setup gets its folder at its first start; its owner record is no progress\n");
}

/* Known: a renamed game has a new save name, as in 0.9.5: it starts without the old
 * progress, and the old folder stays as it was, for the old name. */
static void test_rename_is_a_new_name(void)
{
	char a[512], b[512], p[600];
	write_disc("sdmc:/roms/Rex", "SERIAL=BBPS95101");
	old_game("Rex", "BBPS95101", 160);
	assert(ps1_launch_progress_for_save("sdmc:/roms/Rex.cue", "Rex") == BBP_ROUTE_NEW);
	folder_now(a, sizeof a);
	snprintf(p, sizeof p, "%s/Slot 1/Memory card 1.mcr", a);
	put_card(p, 163, 131072);                                   /* played in 0.9.6 */
	write_disc("sdmc:/roms/Rex Redux", "SERIAL=BBPS95101");
	assert(ps1_launch_progress_for_save("sdmc:/roms/Rex Redux.cue", "Rex Redux") == BBP_ROUTE_NEW);
	folder_now(b, sizeof b);
	assert(strcmp(a, b));
	char q[600];
	snprintf(q, sizeof q, "%s/Slot 1/Memory card 1.mcr", b);
	assert(!exists(q));
	assert(same(p, find(p)));
	assert(ps1_launch_progress_for_save("sdmc:/roms/Rex.cue", "Rex") == BBP_ROUTE_NEW);
	assert(!strcmp(a, folder_now(b, sizeof b)));
	printf("ps1-move-setup: a renamed game is a new save name: no old progress, the old folder kept for the old name\n");
}

static bbm_legacy_choice older_answer_counted(const bbm_legacy_choice_info *info, void *ctx);

/* Upgrade, then 0.9.5 again with play, then 0.9.6 again: the start asks once, and after the answer plays on. */
static void test_upgrade_downgrade_upgrade_asks_once(void)
{
	char a[512], p[600];
	write_disc("sdmc:/roms/Whiskey", "SERIAL=BBPS95601");
	old_game("Whiskey", "BBPS95601", 190);
	put(BBP_STATES_DIR "/Whiskey" BBP_LOOSE_AUTO_EXT, 6000, 191);
	assert(ps1_launch_progress_for_save("sdmc:/roms/Whiskey.cue", "Whiskey") == BBP_ROUTE_NEW);
	folder_now(a, sizeof a);
	put_card(BBP_SAVES_DIR "/Whiskey.srm", 192, 131072);         /* 0.9.5 played it again */
	put(BBP_STATES_DIR "/Whiskey" BBP_LOOSE_AUTO_EXT, 6001, 193);
	struct timespec later[2] = {{.tv_sec = time(NULL) + 3600}, {.tv_sec = time(NULL) + 3600}};
	assert(!utimensat(AT_FDCWD, BBP_SAVES_DIR "/Whiskey.srm", later, 0));
	assert(!utimensat(AT_FDCWD, BBP_STATES_DIR "/Whiskey" BBP_LOOSE_AUTO_EXT, later, 0));
	bbm_cards cards = {.ask = older_answer_counted};
	bbm_set_cards(&cards);
	questions = 0;
	for (int i = 0; i < 3; i++) {
		assert(ps1_launch_progress_for_save("sdmc:/roms/Whiskey.cue", "Whiskey") == BBP_ROUTE_NEW);
		assert(!strcmp(a, folder_now(p, sizeof p)));
	}
	bbm_set_cards(NULL);
	assert(questions == 1);
	snprintf(p, sizeof p, "%s/Slot 1/Memory card 1.mcr", a);
	assert(files_equal(p, BBP_SAVES_DIR "/Whiskey.srm"));        /* the answer took 0.9.5's play */
	snprintf(p, sizeof p, "%s/Slot 1/Continue.state", a);
	assert(files_equal(p, BBP_STATES_DIR "/Whiskey" BBP_LOOSE_AUTO_EXT));
	printf("ps1-move-setup: upgrade, 0.9.5 with play, upgrade again: asked once, then plays on\n");
}

/* R4: a 0.9.5 write left in flight (a .tmp a cut left after a downgrade) never refuses a settled game: the preview and
 * the start play Current. */
static void test_leftover_tmp_plays_current(void)
{
	char a[512], f[512];
	write_disc("sdmc:/roms/Tango", "SERIAL=BBPS95201");
	old_game("Tango", "BBPS95201", 170);
	assert(ps1_launch_progress_for_save("sdmc:/roms/Tango.cue", "Tango") == BBP_ROUTE_NEW);
	folder_now(a, sizeof a);
	write_file(BBP_SAVES_DIR "/Tango.srm.tmp", "partial", 7);
	assert(ps1_settled_route_for_save("sdmc:/roms/Tango.cue", "Tango", f, sizeof f) == BBP_ROUTE_NEW && !strcmp(f, a));
	assert(ps1_launch_progress_for_save("sdmc:/roms/Tango.cue", "Tango") == BBP_ROUTE_NEW);
	assert(!strcmp(a, folder_now(f, sizeof f)));
	printf("ps1-move-setup: a 0.9.5 .tmp left by a cut never refuses a settled game: preview and start play Current\n");
}

/* R6: after Use older, the game's options put the 0.9.6 copy back (the owner-bound Earlier saves every system has). */
static bbm_legacy_choice older_answer(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)info;
	(void)ctx;
	return BBM_CHOICE_USE_OLDER;
}
static bbm_legacy_choice older_answer_counted(const bbm_legacy_choice_info *info, void *ctx)
{
	questions++;
	return older_answer(info, ctx);
}
static int pick_first(const bbm_whole_backup *list, int n, bbm_pick_reason why, void *ctx)
{
	(void)list;
	(void)why;
	(void)ctx;
	return n > 0 ? 0 : -1;
}
static void test_earlier_saves_after_older(void)
{
	char a[512], p[600];
	write_disc("sdmc:/roms/Uni", "SERIAL=BBPS95501");
	old_game("Uni", "BBPS95501", 180);
	assert(ps1_launch_progress_for_save("sdmc:/roms/Uni.cue", "Uni") == BBP_ROUTE_NEW);
	folder_now(a, sizeof a);
	snprintf(p, sizeof p, "%s/Slot 1/Memory card 1.mcr", a);
	put_card(p, 181, 131072);                                   /* played in 0.9.6 */
	const file_t *played = find(p);
	unsigned char *mine = malloc(played->size);
	assert(mine);
	memcpy(mine, played->data, played->size);
	put_card(BBP_SAVES_DIR "/Uni.srm", 182, 131072);             /* then in 0.9.5 again, a session later */
	struct timespec later[2] = {{.tv_sec = time(NULL) + 3600}, {.tv_sec = time(NULL) + 3600}};
	assert(!utimensat(AT_FDCWD, BBP_SAVES_DIR "/Uni.srm", later, 0));
	bbm_cards cards = {.ask = older_answer, .pick_whole = pick_first};
	bbm_set_cards(&cards);
	assert(ps1_launch_progress_for_save("sdmc:/roms/Uni.cue", "Uni") == BBP_ROUTE_NEW);
	folder_now(p, sizeof p);
	snprintf(p, sizeof p, "%s/Slot 1/Memory card 1.mcr", a);
	assert(files_equal(p, BBP_SAVES_DIR "/Uni.srm"));            /* Use older: 0.9.5's card */
	assert(ps1_earlier_saves("sdmc:/roms/Uni.cue") == 1);
	bbp_session_end();
	file_t want = {.data = mine, .size = 131072};
	assert(same(p, &want));                                     /* the 0.9.6 copy is back */
	bbm_set_cards(NULL);
	free(mine);
	printf("ps1-move-setup: after Use older, Earlier saves in the game's options puts the 0.9.6 copy back\n");
}

#include "ps1_playlist_path.h"
#include "app_paths.h"
#include "cold_code.h"
static const char *expected_slot_key;
static int game_state_base(const char *path, const char *key, char *out, size_t cap, unsigned seen[2])
{
	assert(path && out && cap && seen && !strcmp(key, expected_slot_key));
	return 1;
}
#include "group.inc"
#define loose_postcard_key(path,name,cap) card_lookup(path,name,cap,NULL,NULL)

static int unexpected_folder(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	(void)owner; (void)game; (void)ctx;
	abort();
}

static void test_group_card(void)
{
	const char *discs[] = {"sdmc:/roms/Xenogears (USA) (Disc 1).cue", "sdmc:/roms/Xenogears (USA) (Disc 2).cue"};
	const char *cue = "Xenogears (USA) (Disc 1)", *key = "Xenogears _USA_ _Disc 1_";
	char name[512], path[512];
	write_disc("sdmc:/roms/Xenogears (USA) (Disc 1)", NULL);
	write_disc("sdmc:/roms/Xenogears (USA) (Disc 2)", NULL);
	fake_library_add(cue, discs, 2);
	ps1_playlist_path(cue, path, sizeof path);
	assert(!strcmp(path, BBP_M3U_DIR "/Xenogears _USA_ _Disc 1_.m3u") && !exists(path));
	assert(bbp_visit_owner(card_earlier, discs[0], unexpected_folder, NULL, false) == BBP_EARLIER_ABSENT);
	write_file(BBP_STATES_DIR "/Xenogears (USA) (Disc 1).st0", "cue", 3);
	assert(loose_postcard_key(discs[0], name, sizeof name) && !strcmp(name, key));
	assert(bbp_visit_owner(card_earlier, discs[0], unexpected_folder, NULL, false) == BBP_EARLIER_ABSENT);
	write_file(BBP_STATES_DIR "/Xenogears _USA_ _Disc 1_.st1", "play", 4);
	assert(loose_postcard_key(discs[0], name, sizeof name) && !strcmp(name, key));
	expected_slot_key = key;
	unsigned seen[2] = {0};
	assert(card_lookup(discs[0], name, sizeof name, cue, seen));
	assert(!unlink(BBP_STATES_DIR "/Xenogears (USA) (Disc 1).st0"));
	assert(bbp_visit_owner(card_earlier, discs[0], unexpected_folder, NULL, true) == 0);
	int answer = bbp_visit_owner(card_earlier, discs[0], unexpected_folder, NULL, false);
	assert(answer == BBP_EARLIER_FLAT && !strcmp(bb_earlier_problem(answer), Q_EARLIER_FLAT));
	assert(!exists(path));
	assert(real_begin_name(discs[1], NULL, name, sizeof name) && !strcmp(name, cue));
	write_file(path, "/roms/Xenogears (USA) (Disc 1).cue\n", strlen("/roms/Xenogears (USA) (Disc 1).cue\n"));
	assert(real_begin_name(path, NULL, name, sizeof name) && !strcmp(name, key));
	old_game(key, "SLUS12345", 1);
	const char *record = BBP_SAVES_DIR "/Xenogears _USA_ _Disc 1_.id";
	const char *backup = BBP_SAVES_DIR "/Xenogears _USA_ _Disc 1_.id.bak";
	const char *pending = BBP_SAVES_DIR "/Xenogears _USA_ _Disc 1_.id.tmp";
	assert(!rename(record, backup));
	write_file(pending, "pending", 7);
	assert(loose_postcard_key(discs[0], name, sizeof name) && !strcmp(name, key));
	assert(bbp_visit_owner(card_earlier, discs[0], unexpected_folder, NULL, false) == BBP_EARLIER_FLAT);
	assert(!exists(record) && exists(backup) && exists(pending));
	old_game(cue, "SLUS12345", 2);
	write_file(BBP_SAVES_DIR "/Xenogears _USA_ _Disc 1_.id", "broken", 6);
	assert(!loose_postcard_key(discs[0], name, sizeof name));
	assert(bbp_visit_owner(card_earlier, discs[0], unexpected_folder, NULL, true) == BBP_EARLIER_BUSY);
	fake_library_clear();
	fake_library_add(cue, discs, 1);
	assert(loose_postcard_key(discs[0], name, sizeof name) && !strcmp(name, cue));
	const char *actual[] = {"sdmc:/roms/Xenogears (USA).m3u"};
	fake_library_add("Xenogears (USA)", actual, 1);
	assert(loose_postcard_key(actual[0], name, sizeof name) && !strcmp(name, "Xenogears (USA)"));
	fake_library_clear();
	char longkey[140];
	memset(longkey, 'A', 137);
	strcpy(longkey + 137, "é");
	fake_library_add(longkey, discs, 2);
	assert(loose_postcard_key(discs[0], name, sizeof name));
	assert(strlen(name) == 136 && !strncmp(name, longkey, 127) && name[127] == ' ');
	fake_library_clear();
	puts("Grouped PlayStation card identity, flat saves and conflicting families PASS");
}

static int expected_ps1_folder(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	assert(owner && owner->game_dir[0] && game && game->progress_dir);
	if (ctx) snprintf((char *)ctx, 512, "%s", owner->game_dir);
	return 1;
}

static void test_multidisc_save_slots(void)
{
	/* Multi-disc PS1 (Disc 2): never-played -> on-demand folder creation; 0.9.5 loose saves -> on-demand move! */
	const char *discs[] = {"sdmc:/roms/Lunar (USA) (Disc 1).cue", "sdmc:/roms/Lunar (USA) (Disc 2).cue"};
	const char *cue = "Lunar (USA) (Disc 1)";
	write_disc("sdmc:/roms/Lunar (USA) (Disc 1)", NULL);
	write_disc("sdmc:/roms/Lunar (USA) (Disc 2)", NULL);
	fake_library_add(cue, discs, 2);
	char folder[512] = {0};
	assert(bbp_visit_owner_ex(card_earlier, discs[1], expected_ps1_folder, folder, false, BBP_VISIT_CREATE) == 1);
	assert(folder[0] && exists(folder));
	fake_library_clear();

	/* Multi-disc PS1 (Disc 2) with 0.9.5 loose saves: CREATE returns FLAT, MOVE_FLAT moves cleanly! */
	const char *discs2[] = {"sdmc:/roms/Grandia (USA) (Disc 1).cue", "sdmc:/roms/Grandia (USA) (Disc 2).cue"};
	const char *cue2 = "Grandia (USA) (Disc 1)", *key2 = "Grandia _USA_ _Disc 1_";
	write_disc("sdmc:/roms/Grandia (USA) (Disc 1)", NULL);
	write_disc("sdmc:/roms/Grandia (USA) (Disc 2)", NULL);
	fake_library_add(cue2, discs2, 2);
	write_file(BBP_STATES_DIR "/Grandia _USA_ _Disc 1_.st1", "disc2-save", 10);
	assert(bbp_visit_owner_ex(card_earlier, discs2[1], unexpected_folder, NULL, false, BBP_VISIT_CREATE) == BBP_EARLIER_FLAT);
	folder[0] = 0;
	assert(bbp_visit_owner_ex(card_earlier, discs2[1], expected_ps1_folder, folder, false,
		BBP_VISIT_CREATE | BBP_VISIT_MOVE_FLAT) == 1);
	assert(folder[0] && exists(folder));
	char moved_st[600];
	snprintf(moved_st, sizeof moved_st, "%s/Slot 1/Postcard 2.state", folder);
	assert(exists(moved_st));
	(void)key2;
	fake_library_clear();
	puts("Multi-disc PS1 Disc 2 on-demand folder creation and 0.9.5 move PASS");
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	if (argc == 2 && !strcmp(argv[1], "group")) { test_group_card(); test_multidisc_save_slots(); return 0; }
	if (argc == 2 && !strcmp(argv[1], "upgrade")) { test_upgrade_alias(); return 0; }
	test_folders_in_saves_are_not_progress();
	test_game_code_cards_stay();
	test_folder_is_the_save_name();
	test_non_ascii_names();
	test_near_limit_names();
	test_rename_is_a_new_name();
	test_same_file_name_two_games();
	test_fresh_game_after_setup();
	test_same_name_slot_owner();
	test_many_same_name_owners();
	test_leftover_tmp_plays_current();
	test_earlier_saves_after_older();
	test_upgrade_downgrade_upgrade_asks_once();
	test_listed_file_never_left_behind();
	test_card_appearing_after_move_asks();
	test_game_named_like_a_new_folder();
	seed_card();
#ifdef PS1_SETUP_DIAG
	ps1_plan_scope(true);
	for (unsigned g = 0; g < NGAMES; g++) {
		bb_move_plan pl;
		bool ok = ps1_plan_path(paths[g], &pl);
		printf("diag plan %s ok=%d files=%u cards=%u\n", paths[g], ok, pl.files, pl.by_kind[BB_PLAN_MEMORY_CARD]);
	}
	ps1_plan_scope(false);
#endif
	bbm_progress_store store;
	bbm_progress_init(&store);
	bbm_plan_batch batch = {.count = NGAMES, .plan = plan_item, .move = move_item};
	bbm_totals totals = bbm_move_all_planned(&store, &batch);
	ps1_plan_scope(false);
	bbm_progress progress;
	assert(bbm_progress_read(&store, &progress));
	printf("ps1-move-setup: batch %u/%u files, %u failed, moved %u, failed %u, plan failed %u\n",
		progress.files_done, progress.files_total, progress.failed_files, totals.moved, totals.failed, totals.plan_failed);
	assert(!totals.failed && !totals.plan_failed);

	unsigned checked = 0;
	for (unsigned g = 0; g < NGAMES; g++) {
		const game_t *G = &games[g];
		char folder[512];
		assert(ps1_route_for_save(paths[g], G->save, folder, sizeof folder) == BBP_ROUTE_NEW);
		for (unsigned i = 0; i < nfiles; i++) {
			char rel[160], dst[700];
			if (!target_of(files[i].path, G, rel, sizeof rel)) continue;
			snprintf(dst, sizeof dst, "%s/%s", folder, rel);
			if (!same(dst, &files[i])) {
				fprintf(stderr, "ps1-move-setup: %s did not arrive as %s\n", files[i].path, dst);
				assert(!"a 0.9.5 progress file was left behind");
			}
			assert(same(files[i].path, &files[i]));   /* and the 0.9.5 file keeps its bytes */
			checked++;
		}
		char on[600];
		snprintf(on, sizeof on, "%s/Slot 1/Cheats on.ini", folder);
		assert(!access(on, F_OK));
	}
	/* the shared cards are no game's: still at their 0.9.5 paths, byte for byte, and copied nowhere */
	assert(same(BBP_SAVES_DIR "/pcsx-card1.mcd", find(BBP_SAVES_DIR "/pcsx-card1.mcd")));
	assert(same(BBP_SAVES_DIR "/pcsx-card2.mcd", find(BBP_SAVES_DIR "/pcsx-card2.mcd")));
	assert(access(BB_PROGRESS_ROOT "/PlayStation/Shared", F_OK));
	printf("ps1-move-setup: Setup's batch moved all %u 0.9.5 files of 5 games (cards, a damaged card; Game Code cards stay) byte for byte\n", checked);
	return 0;
}
