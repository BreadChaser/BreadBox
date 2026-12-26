// Host test for cards.c in a folder build: a moved game's cards share the game's backup group, and each card is
// found, offered and restored only by its own name there:
// - the two private ports (Save Slots' copies of the shared cards): a damaged card 2 is offered card 2's copy, never
//   card 1's newer one, and the Backups list's card 2 entry is written into card 2
// - a 512-byte card whose only good copy is one the move carried from the 0.9.5 ring is offered that copy, behind 36
//   newer copies of the other card
#define _GNU_SOURCE
#include <string.h>
#include "libretro.h"
#include "app_log.h"
#include "memory_cards.h"
#include "../../../systems/ps1/emu.h"
#include "../../../systems/ps1/ps1_progress_paths.h"
#include "clip.h"
#include "history.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../common/test_tmpdir.h"
#include <assert.h>
#define TRACE_DIRECTORIES
#include "../../common/launch_trace.h"

int __real_stat(const char *,struct stat *);
int __wrap_stat(const char *path,struct stat *st)
{
 trace_op("stat %s",path);
 return trace_stat(__real_stat(path,st),st);
}
FILE *__real_fopen(const char *,const char *);
FILE *__wrap_fopen(const char *path,const char *mode)
{
 trace_op("%s %s",mode,path);
 return __real_fopen(path,mode);
}
size_t __real_fread(void *,size_t,size_t,FILE *);
size_t __wrap_fread(void *buf,size_t z,size_t n,FILE *f)
{
 size_t got=__real_fread(buf,z,n,f);
 trace_bytes("read",buf,got*z);
 return got;
}
DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *path)
{
 trace_op("opendir %s",path);
 return __real_opendir(path);
}

#define CARD (128 * 1024)
static unsigned char ram[CARD];
char Mcd1Data[CARD], Mcd2Data[CARD];
bool clip_replay_session;
static int failures, checks;
static char ctx[120];
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #c, ctx); } } while (0)

void *retro_get_memory_data(unsigned id) { (void)id; return ram; }
size_t retro_get_memory_size(unsigned id) { (void)id; return sizeof(ram); }
u64 osGetTime(void) { return 1000; }
void log_printf(const char *fmt, ...) { (void)fmt; }
void emu_osd(const char *text) { (void)text; }
void emu_osd_alert(const char *text) { (void)text; }
void __real_LoadMcd(int mcd, char *str) { (void)mcd; (void)str; }
void __wrap_LoadMcd(int mcd, char *str);
int safe_test_rename(const char *from, const char *to) { return access(to, F_OK) == 0 ? -1 : rename(from, to); }
size_t safe_test_fwrite(const void *p, size_t size, size_t n, FILE *f) { return fwrite(p, size, n, f); }
size_t safe_test_fread(void *p, size_t size, size_t n, FILE *f) { return fread(p, size, n, f); }
int safe_test_fclose(FILE *f) { return fclose(f); }

/* The moved game's route (ps1_progress_paths.c): Save Slots gave it private copies of both shared ports, in "Slot 1"
 * of its folder, one backup group. */
#define FOLDER BB_PROGRESS_ROOT "/PlayStation/Game [DISC-11223344]"
#define GROUP BBP_PROGRESS_BACKUPS_DIR "/ps1-DISC-11223344-11223344-1"
static int refused_ports;   /* the session's answer for these ports: none (a Save Slots playthrough without a copy) */
int ps1_progress_card_route(char *out, size_t cap, const char *core_path)
{
	const char *leaf = strrchr(core_path, '/');
	if (!leaf || strncmp(leaf, "/pcsx-card", 10)) return 0;
	if (refused_ports & (1 << (leaf[10] - '1'))) return -1;
	return snprintf(out, cap, "%s/Slot 1/Memory card %c.mcr", FOLDER, leaf[10]) < (int)cap ? 1 : -1;
}
const char *ps1_progress_card_backup_group(const char *core_path) { (void)core_path; return GROUP; }
const char *ps1_progress_active_backup_group(void) { return GROUP; }
void ps1_progress_clear(void) {}

static void sum(unsigned char *c)
{
	for (int f = 0; f < 16; f++) {
		unsigned char x = 0;
		for (int i = 0; i < 127; i++) x ^= c[f * 128 + i];
		c[f * 128 + 127] = x;
	}
}
static void pattern(void *card, int seed)
{
	unsigned char *c = card;
	for (int i = 0; i < CARD; i++) c[i] = (unsigned char)(i * seed + seed);
	c[0] = 'M'; c[1] = 'C';
	sum(c);
}
static void put(const char *path, const void *d, size_t n)
{
	char dir[600];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = strchr(dir + 1, '/'); p; p = strchr(p + 1, '/')) { *p = 0; mkdir(dir, 0777); *p = '/'; }
	FILE *f = fopen(path, "wb");
	fwrite(d, 1, n, f);
	fclose(f);
}
static bool file_is(const char *path, const void *want)
{
	static unsigned char buf[CARD + 1];
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	size_t n = fread(buf, 1, sizeof(buf), f);
	fclose(f);
	return n == CARD && !memcmp(buf, want, CARD);
}
/* a copy in the game's group under the given card name ("." + file name without extension) */
static void copy_in_group(int seq, const char *kind, long when, const char *card, const void *data)
{
	char path[700];
	snprintf(path, sizeof path, "%s/%08d-%s-%ld.%s", GROUP, seq, kind, when, card);
	put(path, data, CARD);
}

static void two_private_ports(void)
{
	unsigned char old2[CARD], new1[CARD], live1[CARD];
	pattern(old2, 7);
	pattern(new1, 9);
	pattern(live1, 11);
	snprintf(ctx, sizeof ctx, "two private ports");
	put(FOLDER "/Slot 1/Memory card 1.mcr", live1, CARD);
	put(FOLDER "/Slot 1/Memory card 2.mcr", "damaged", 7);
	copy_in_group(1, "session", 2000, "Memory card 2", old2);   /* card 2's own copy, older */
	copy_in_group(2, "session", 3000, "Memory card 1", new1);   /* card 1's, newer and the same size */
	char p1[] = BBP_SAVES_DIR "/pcsx-card1.mcd", p2[] = BBP_SAVES_DIR "/pcsx-card2.mcd";
	/* From core requests through acceptance, including damaged card 2
	 * recovery. Keep the fixture's own verification reads outside. */
	trace_start();
	__wrap_LoadMcd(1, p1);
	__wrap_LoadMcd(2, p2);
	cards_begin("game.srm");   /* card 1 is a core card here: the SRM is not in use */
	char label[600];
	CHECK(cards_trouble(label, sizeof label) == CARD_TROUBLE_DAMAGED);
	hist_entry_t copy;
	CHECK(cards_trouble_backup(&copy) && copy.when == 2000);   /* card 2's copy, not card 1's newer one */
	CHECK(cards_trouble_restore(&copy));
	cards_session_started();
	trace_end("ps1-card-recovery",
	          "4a3d84513e67ccff06ad4fd82c983ad1d829fb0b925f507c6d2bc179aaea3e2e",
	          "b0aa5292234dfc5017d578d8af66dbd70ccc9decb108240c8d043c2041f78e59");
	CHECK(file_is(FOLDER "/Slot 1/Memory card 2.mcr", old2) && file_is(FOLDER "/Slot 1/Memory card 1.mcr", live1));
	/* the Backups list: each card shows its own copies, and a card 2 entry goes into card 2 */
	char group[300], ext[16];
	const char *name;
	CHECK(cards_backup_group(0, group, sizeof group, ext, sizeof ext, &name) && !strcmp(ext, ".Memory card 1"));
	CHECK(cards_backup_group(1, group, sizeof group, ext, sizeof ext, &name) && !strcmp(ext, ".Memory card 2"));
	hist_entry_t e[16];
	int n = history_list(GROUP, true, e, 16), pick = -1;
	for (int i = 0; i < n; i++)
		if (!strcmp(e[i].ext, ".Memory card 2") && e[i].when == 2000) pick = i;
	CHECK(pick >= 0);
	memcpy(Mcd2Data, new1, CARD);   /* card 2 as the game has it now */
	CHECK(pick >= 0 && cards_put_back(&e[pick]) == CARD_RESTORE_DONE);
	CHECK(file_is(FOLDER "/Slot 1/Memory card 2.mcr", old2) && file_is(FOLDER "/Slot 1/Memory card 1.mcr", live1));
	cards_end();
}

static void carried_copy_restores(void)
{
	unsigned char old[CARD];
	pattern(old, 13);
	snprintf(ctx, sizeof ctx, "carried 0.9.5 copy");
	put(FOLDER "/Slot 1/Memory card 1.mcr", old, 512);   /* cut to 512 bytes, no .bak */
	/* the move carried the 0.9.5 ring's "<save>.srm" copy under the moved card's name */
	copy_in_group(3, "day", 1500, "Memory card 1", old);
	/* 36 newer copies of the other card, as many as the picker lists: card 1's own copy is still found */
	unsigned char other[CARD];
	pattern(other, 17);
	for (int i = 0; i < 36; i++)
		copy_in_group(10 + i, i % 2 ? "pin" : "day", 4000 + i, "Memory card 2", other);
	memset(ram, 0, sizeof ram);
	cards_begin(FOLDER "/Slot 1/Memory card 1.mcr");
	char label[600];
	CHECK(cards_trouble(label, sizeof label) == CARD_TROUBLE_DAMAGED);
	hist_entry_t copy;
	CHECK(cards_trouble_backup(&copy) && copy.when == 1500);
	CHECK(cards_trouble_restore(&copy) && file_is(FOLDER "/Slot 1/Memory card 1.mcr", old) && !memcmp(ram, old, CARD));
	cards_end();
}

#include "card_queue.h"

/* A Save Slots playthrough without its own copy of a shared card (a mode changed to Shared after the slot was made):
 * the card every game shares is never opened, read or written, Try again and "play with an empty card" never open it,
 * and the start ends at the question; the other port plays its own copy. */
static void shared_card_without_copy(void)
{
	unsigned char shared[CARD], own2[CARD];
	pattern(shared, 19);
	pattern(own2, 23);
	snprintf(ctx, sizeof ctx, "shared card without the slot's copy");
	put(BBP_SAVES_DIR "/pcsx-card1.mcd", shared, CARD);
	put(FOLDER "/Slot 1/Memory card 2.mcr", own2, CARD);
	refused_ports = 1;
	char p1[] = BBP_SAVES_DIR "/pcsx-card1.mcd", p2[] = BBP_SAVES_DIR "/pcsx-card2.mcd";
	__wrap_LoadMcd(1, p1);
	__wrap_LoadMcd(2, p2);
	memset(Mcd1Data, 0x5a, CARD);
	cards_begin("game.srm");
	char label[600];
	CHECK(cards_trouble(label, sizeof label) == CARD_TROUBLE_SLOT && strstr(label, "pcsx-card1.mcd"));
	CHECK(Mcd1Data[0] == 0x5a && Mcd1Data[CARD - 1] == 0x5a);    /* nothing read into the core's card */
	CHECK(!memcmp(Mcd2Data, own2, CARD));                         /* the other port: its own copy */
	CHECK(!cards_retry() && cards_trouble(label, sizeof label) == CARD_TROUBLE_SLOT);
	cards_accept();
	CHECK(cards_trouble(label, sizeof label) == CARD_TROUBLE_SLOT);
	memset(Mcd1Data, 0x33, CARD);                                 /* the game would save */
	hold_card = true;
	unsigned char first[CARD], last[CARD];
	pattern(first, 29);
	pattern(last, 31);
	memcpy(Mcd2Data, first, CARD);
	CHECK(!cards_check() && queued_card);
	memcpy(Mcd2Data, last, CARD);
	(void)cards_save_now();
	CHECK(!queued_card && file_is(FOLDER "/Slot 1/Memory card 2.mcr", last));
	CHECK(file_is(FOLDER "/Slot 1/Memory card 2.mcr.bak", first));
	hold_card = false;
	CHECK(file_is(BBP_SAVES_DIR "/pcsx-card1.mcd", shared));       /* the shared card is never written */
	char bak[] = BBP_SAVES_DIR "/pcsx-card1.mcd.bak";
	CHECK(access(bak, F_OK) != 0);
	cards_end();
	refused_ports = 0;
}

int main(void)
{
	char dir[4096];
	if (!test_mkdtemp(dir, sizeof(dir), "ps1-cards-folders") || chdir(dir)) return 2;
	char ext[16];
	ps1_card_backup_ext(ext, FOLDER "/Slot 1/Memory card 1.mcr");
	CHECK(!strcmp(ext, ".Memory card 1"));
	two_private_ports();
	/* Acceptance now writes a newer session snapshot. Give the carried
	 * 0.9.5 ring its own card tree, so it is the only recovery source. */
	if (mkdir("carried",0700) || chdir("carried")) return 2;
	carried_copy_restores();
	shared_card_without_copy();
	printf("memory cards in game folders: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
