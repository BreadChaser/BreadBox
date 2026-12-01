/* The bundled cheat lists and the per-game cheat list on top of them (app/ui/bb_cheatdb.c, bb_cheats.c).
 * Run by run.sh in a directory holding the lists (packed from fixture.py) and the "sdmc:" / "romfs:" folders.
 * Every allocation goes through the wrappers below: they count the heap in use (and its peak) so the tests hold the
 * code to a ceiling, and they fail the Nth allocation on request. */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "bb_cheatdb.h"
#include "bb_cheats.h"

static long fail_at = -1, allocs;
static size_t heap_now, heap_peak;
typedef struct { size_t size, pad; } hdr;
void *__real_malloc(size_t), *__real_calloc(size_t, size_t), *__real_realloc(void *, size_t);
void __real_free(void *);
static bool fail_all;
static int fails(void) { return fail_at >= 0 && (fail_all ? allocs++ >= fail_at : allocs++ == fail_at); }
static void *counted(void *raw, size_t n)
{
	if (!raw) return NULL;
	((hdr *)raw)->size = n;
	heap_now += n;
	if (heap_now > heap_peak) heap_peak = heap_now;
	return (hdr *)raw + 1;
}
void *__wrap_malloc(size_t n) { return fails() ? NULL : counted(__real_malloc(n + sizeof(hdr)), n); }
void *__wrap_calloc(size_t a, size_t b)
{
	void *p = fails() ? NULL : __real_calloc(1, a * b + sizeof(hdr));
	return counted(p, a * b);
}
void __wrap_free(void *p)
{
	if (!p) return;
	hdr *h = (hdr *)p - 1;
	heap_now -= h->size;
	__real_free(h);
}
void *__wrap_realloc(void *p, size_t n)
{
	if (!p) return __wrap_malloc(n);
	hdr *h = (hdr *)p - 1;
	if (fails()) return NULL;
	size_t old = h->size;
	hdr *g = __real_realloc(h, n + sizeof(hdr));
	if (!g) return NULL;
	heap_now = heap_now - old + n;
	g->size = n;
	if (heap_now > heap_peak) heap_peak = heap_now;
	return g + 1;
}
char *__wrap_strdup(const char *s)
{
	size_t n = strlen(s) + 1;
	char *p = __wrap_malloc(n);
	return p ? memcpy(p, s, n) : NULL;
}
static void peak_reset(void) { heap_peak = heap_now; }

static unsigned set_calls, reset_calls;
static char last_code[64];
static unsigned last_index;
static bool last_enabled;
static void cheat_reset(void) { reset_calls++; set_calls = 0; last_code[0] = 0; }
static void cheat_set(unsigned i, bool on, const char *code) { set_calls++; last_index = i; last_enabled = on; snprintf(last_code, sizeof(last_code), "%s", code); }

static size_t slurp(const char *path, unsigned char *buf, size_t cap)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	size_t n = fread(buf, 1, cap, f);
	fclose(f);
	return n;
}
static void spit(const char *path, const unsigned char *buf, size_t n)
{
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(buf, 1, n, f) == n);
	fclose(f);
}
/* a list of one record of a database, with every row available */
static bb_cheatlist *list_of(const char *path, const char *key4, unsigned *entries)
{
	bb_cheatdb db;
	uint32_t record;
	assert(bb_cheatdb_open(&db, path) && bb_cheatdb_find(&db, (const uint8_t *)key4, &record));
	if (entries) assert(bb_cheatdb_entries(&db, record, entries));
	bb_cheatlist *l = bb_cheatlist_open(&db, &record, 1, NULL, 0, true);
	assert(l);
	return l;
}
static int each_count;
static bool count_visit(void *user, unsigned row, uint64_t hash, const char *desc, const char *code, char type)
{
	(void)user; (void)desc; (void)row;
	each_count++;
	assert(hash == bb_cheat_hash(code) && strchr("pcgn", type));
	return true;
}

static void reader(void)
{
	bb_cheatdb db;
	uint32_t record, entries;
	char type;
	assert(bb_cheatdb_open(&db, "romfs:/cheats/gba.bbc"));
	assert(db.key_len == 4 && db.count == 2);   /* the locked game has no list */
	assert(!bb_cheatdb_find(&db, (const uint8_t *)"\x99\x99\x99\x99", &record));   /* an unknown game: nothing */
	bb_cheatdb_close(&db);
	unsigned n;
	bb_cheatlist *l = list_of("romfs:/cheats/gba.bbc", "\x11\x11\x11\x11", &n);
	assert(n == 4 && bb_cheatlist_count(l) == 4);
	assert(!strcmp(bb_cheatlist_row(l, 0, &type), "Max Money") && type == 'c');
	assert(!strcmp(bb_cheatlist_row(l, 3, &type), "Quote \"inside\" and caf\xc3\xa9"));   /* quotes and accents arrive whole */
	char *desc, *code = bb_cheatlist_code(l, 0, &desc);
	assert(code && !strcmp(code, "82003AB0 0063") && !strcmp(desc, "Max Money"));
	free(code); free(desc);
	assert(!bb_cheatlist_row(l, 4, &type));
	each_count = 0;
	assert(bb_cheatlist_each(l, count_visit, NULL) && each_count == 4);
	bb_cheatlist_close(l);
	assert(!strcmp(bb_cheatdb_type_note('c'), "CodeBreaker") && !strcmp(bb_cheatdb_type_note('n'), "Game Genie") &&
	       !strcmp(bb_cheatdb_type_note('g'), "GameShark") && !strcmp(bb_cheatdb_type_note(0), "Cheat"));

	/* the PlayStation list: keys are names; two games listed together show a code once */
	assert(bb_cheatdb_open(&db, "romfs:/cheats/ps1.bbc") && db.key_len >= 32 && db.count == 2);
	uint8_t name[BB_CHEATDB_MAX_KEY];
	assert(bb_cheatdb_record(&db, 1, name) && !strcmp((char *)name, "Test Game (USA) (GameShark)"));
	assert(bb_cheatdb_entries(&db, 1, &entries) && entries == 2);
	assert(!bb_cheatdb_find(&db, (const uint8_t *)"Test", &record));   /* only 4-byte-key lists are searched */
	assert(!bb_cheatdb_record(&db, 2, name));
	uint32_t both[2] = {0, 1};
	l = bb_cheatlist_open(&db, both, 2, NULL, 0, true);
	assert(l && bb_cheatlist_count(l) == 3);
	assert(!strcmp(bb_cheatlist_row(l, 0, &type), "Pal only") || !strcmp(bb_cheatlist_row(l, 0, &type), "Infinite Lives \"N. Sanity Beach\" Stage"));
	const char *long_row = bb_cheatlist_row(l, 2, &type);
	assert(long_row && (strlen(long_row) > 150 || strlen(bb_cheatlist_row(l, 1, &type)) > 150 || strlen(bb_cheatlist_row(l, 0, &type)) > 150));
	bb_cheatlist_close(l);

	/* Game Boy and Color: the CRC-32 of the ROM, big endian */
	assert(bb_cheatdb_open(&db, "romfs:/cheats/gb.bbc") && db.count == 3);
	bb_cheatdb_close(&db);
	l = list_of("romfs:/cheats/gb.bbc", "\xDE\xAD\xBE\xEF", NULL);
	assert(bb_cheatlist_count(l) == 2 && !strcmp(bb_cheatlist_row(l, 1, &type), "Game Genie") && type == 'n');
	bb_cheatlist_close(l);
	l = list_of("romfs:/cheats/gb.bbc", "\x0B\xAD\xF0\x0D", NULL);
	assert(bb_cheatlist_count(l) == 1 && !strcmp(bb_cheatlist_row(l, 0, &type), "Vidas infinitas caf\xc3\xa9"));
	bb_cheatlist_close(l);
	assert(!bb_cheatdb_open(&db, "romfs:/cheats/missing.bbc"));
}

/* A damaged file is refused by the check that sees it, and never crashes: at open, at a game's table or at a block. */
static void touch_all(const char *path)
{
	bb_cheatdb db;
	uint32_t record;
	if (!bb_cheatdb_open(&db, path)) return;
	for (uint32_t r = 0; r < db.count; r++) {
		bb_cheatlist *l = bb_cheatlist_open(&db, &r, 1, NULL, 0, true);
		if (!l) continue;
		char type;
		for (unsigned i = 0; i < bb_cheatlist_count(l); i++) {
			if (!bb_cheatlist_row(l, i, &type)) break;
			free(bb_cheatlist_code(l, i, NULL));
		}
		bb_cheatlist_each(l, count_visit, NULL);
		db.file = NULL;   /* the list owns the file; open again for the next record */
		bb_cheatlist_close(l);
		if (!bb_cheatdb_open(&db, path)) return;
	}
	(void)record;
	bb_cheatdb_close(&db);
}

static void damaged(void)
{
	static unsigned char good[1 << 16], bad[1 << 16];
	size_t n = slurp("romfs:/cheats/gba.bbc", good, sizeof(good));
	bb_cheatdb db;
	uint32_t data_offset = good[20] | good[21] << 8 | good[22] << 16 | (uint32_t)good[23] << 24;
	for (size_t cut = 0; cut < n; cut += n < 400 ? 1 : 37) {   /* cut anywhere */
		spit("romfs:/cheats/bad.bbc", good, cut);
		assert(!bb_cheatdb_open(&db, "romfs:/cheats/bad.bbc"));
	}
	memcpy(bad, good, n); bad[n] = 0;
	spit("romfs:/cheats/bad.bbc", bad, n + 1);   /* padded */
	assert(!bb_cheatdb_open(&db, "romfs:/cheats/bad.bbc"));
	for (unsigned byte = 0; byte < 32; byte++) {   /* any header byte */
		memcpy(bad, good, n); bad[byte] ^= 0x40;
		spit("romfs:/cheats/bad.bbc", bad, n);
		assert(!bb_cheatdb_open(&db, "romfs:/cheats/bad.bbc"));
	}
	for (size_t at = 32; at < n; at++) {   /* any other byte: index, tables, blocks: refused where it is read, no crash */
		memcpy(bad, good, n); bad[at] ^= 0x01;
		spit("romfs:/cheats/bad.bbc", bad, n);
		touch_all("romfs:/cheats/bad.bbc");
	}
	(void)data_offset;
	/* not a database at all */
	spit("romfs:/cheats/bad.bbc", (const unsigned char *)"cheats = 1\ncheat0_desc = \"x\"\n", 28);
	assert(!bb_cheatdb_open(&db, "romfs:/cheats/bad.bbc"));
	spit("romfs:/cheats/bad.bbc", (const unsigned char *)"", 0);
	assert(!bb_cheatdb_open(&db, "romfs:/cheats/bad.bbc"));
}

static unsigned char key_axve[4] = {0x11, 0x11, 0x11, 0x11};
static unsigned char key_big[4] = {0, 0, 0xB1, 0x60};
#define CHT "sdmc:/3ds/BreadBox/cheats/gba/"

static void list(void)
{
	bb_cheats c = {0};
	struct stat st;
	/* off by default; opening reads the player's file only, and the screen opens the bundled list */
	bb_cheats_open(&c, "gba", "game-one", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 20);
	assert(bb_cheats_count(&c) == 0 && set_calls == 0 && !stat(CHT, &st) && stat(CHT "game-one.cht", &st));
	bb_cheats_enter(&c);
	assert(bb_cheats_count(&c) == 4 && !strcmp(bb_cheats_label(&c, 0), "Max Money") && !strcmp(bb_cheats_note(&c, 0), "CodeBreaker"));
	for (unsigned i = 0; i < 4; i++) assert(!bb_cheats_enabled(&c, i));

	/* a code on: applied, and written to the game's file (the player's file holds it) */
	assert(bb_cheats_toggle(&c, 1) && bb_cheats_enabled(&c, 1) && set_calls == 1 && !strcmp(last_code, "000084F5 000A+100193C0 0007"));
	char text[512] = "";
	slurp(CHT "game-one.cht", (unsigned char *)text, sizeof(text) - 1);
	assert(strstr(text, "cheats = 1\n") && strstr(text, "cheat0_desc = \"Two lines\"") && strstr(text, "cheat0_enable = true"));
	assert(!strstr(text, "Max Money"));   /* a bundled code that is off is not written */
	assert(bb_cheats_nth_on(&c, 0) == 1 && bb_cheats_nth_on(&c, 1) == -1);
	bb_cheats_leave(&c);
	assert(bb_cheats_count(&c) == 1 && !strcmp(bb_cheats_label(&c, 0), "Two lines") && bb_cheats_enabled(&c, 0));   /* now the player's own */
	bb_cheats_close(&c);
	assert(reset_calls > 0);

	/* a new session: it is on and applied before the screen is opened; the screen lists it once, first */
	bb_cheats_open(&c, "gba", "game-one", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 20);
	assert(bb_cheats_count(&c) == 1 && set_calls == 1 && last_index == 0);
	bb_cheats_enter(&c);
	assert(bb_cheats_count(&c) == 4 && !strcmp(bb_cheats_label(&c, 0), "Two lines") && !strcmp(bb_cheats_label(&c, 1), "Max Money"));
	assert(bb_cheats_toggle(&c, 0) && !bb_cheats_enabled(&c, 0) && set_calls == 0);
	assert(bb_cheats_toggle(&c, 2) && bb_cheats_enabled(&c, 2));   /* a bundled one on again */
	assert(bb_cheats_toggle(&c, 2) && !bb_cheats_enabled(&c, 2));  /* and off: not written any more */
	slurp(CHT "game-one.cht", (unsigned char *)text, sizeof(text) - 1);
	assert(strstr(text, "cheats = 1\n"));
	bb_cheats_close(&c);

	/* the core's limit of cheats on at once */
	bb_cheats_open(&c, "gba", "game-two", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 2);
	bb_cheats_enter(&c);
	assert(bb_cheats_toggle(&c, 0) && bb_cheats_toggle(&c, 1) && !bb_cheats_toggle(&c, 2) && !bb_cheats_enabled(&c, 2));
	assert(strstr(bb_cheats_refusal(&c), "Too many") && set_calls == 2);
	assert(bb_cheats_toggle(&c, 0) && !bb_cheats_enabled(&c, 0) && bb_cheats_toggle(&c, 2));   /* off, then another on */
	bb_cheats_close(&c);

	/* the player's own codes come first; a bundled code the player already has is not listed twice */
	const char *own = "cheats = 2\ncheat0_desc = \"My money\"\ncheat0_code = \"82003ab0 0063\"\ncheat0_enable = true\n"
	                  "cheat1_desc = \"Mine\"\ncheat1_code = \"32000099 0001\"\ncheat1_enable = false\n";
	spit(CHT "game-three.cht", (const unsigned char *)own, strlen(own));
	bb_cheats_open(&c, "gba", "game-three", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 20);
	assert(bb_cheats_count(&c) == 2 && bb_cheats_enabled(&c, 0) && set_calls == 1);
	bb_cheats_enter(&c);
	assert(bb_cheats_count(&c) == 2 + 3 && !strcmp(bb_cheats_label(&c, 0), "My money") && !strcmp(bb_cheats_note(&c, 0), "Cheat"));
	assert(bb_cheats_add(&c, "Added", "32000098 0002") && bb_cheats_count(&c) == 6 && !strcmp(bb_cheats_label(&c, 2), "Added"));
	bb_cheats_close(&c);
	bb_cheats_open(&c, "gba", "game-three", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 20);
	assert(bb_cheats_count(&c) == 3 && set_calls == 1);
	bb_cheats_close(&c);

	/* an unknown game, a missing list and a damaged list: only the player's own codes, no crash */
	uint8_t other[4] = {0x99, 0x99, 0x99, 0x99};
	bb_cheats_open(&c, "gba", "game-four", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", other, 20);
	bb_cheats_enter(&c);
	assert(bb_cheats_count(&c) == 0 && !c.unavailable);
	bb_cheats_close(&c);
	bb_cheats_open(&c, "gba", "game-four", cheat_reset, cheat_set, "romfs:/cheats/none.bbc", key_axve, 20);
	bb_cheats_enter(&c);
	assert(bb_cheats_count(&c) == 0);
	bb_cheats_close(&c);
	bb_cheats_open(&c, "gba", "game-four", cheat_reset, cheat_set, "romfs:/cheats/bad.bbc", key_axve, 20);
	bb_cheats_enter(&c);
	assert(bb_cheats_count(&c) == 0);
	bb_cheats_close(&c);
	bb_cheats_open(&c, "gba", "game-five", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", NULL, 20);   /* no key */
	bb_cheats_enter(&c);
	assert(bb_cheats_count(&c) == 0);
	bb_cheats_close(&c);
}

/* The worst list shipped has 8,189 entries. The screen holds its block tables, a row cache and three inflated blocks
 * (never the list); a running game holds the codes that are on. Both are held to a ceiling. */
#define BIG_ENTRIES 8190   /* 8,189 and one long code */
static void big(void)
{
	bb_cheats c = {0};
	size_t base = heap_now;
	bb_cheats_open(&c, "gb", "big-game", cheat_reset, cheat_set, "romfs:/cheats/gb.bbc", key_big, 0);
	peak_reset();
	clock_t t0 = clock();
	bb_cheats_enter(&c);
	double ms = (clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
	assert(bb_cheats_count(&c) == BIG_ENTRIES && !c.unavailable && ms < 1000);   /* under ASan on a PC; a 3DS is slower, but this is a single pass */
	size_t opened = heap_now - base;
	/* every row is reachable and right; the screen asks for rows in windows, here every row once and the last again */
	char name[32];
	for (unsigned i = 0; i < BIG_ENTRIES - 1; i++) {
		snprintf(name, sizeof(name), "Big cheat %u", i);
		assert(!strcmp(bb_cheats_label(&c, i), name));
	}
	assert(!strcmp(bb_cheats_label(&c, BIG_ENTRIES - 1), "Long code") && !strcmp(bb_cheats_note(&c, 5), "GameShark"));
	assert(bb_cheats_toggle(&c, 4321) && bb_cheats_toggle(&c, BIG_ENTRIES - 1) && set_calls == 2);
	size_t screen_peak = heap_peak - base;
	printf("heap: 8,190-row list open %zu B (peak %zu B); ", opened, screen_peak);
	assert(opened < 40 * 1024 && screen_peak < 64 * 1024);   /* no user entries: no row map; blocks and rows only */
	bb_cheats_leave(&c);
	size_t running = heap_now - base;
	printf("two cheats on %zu B; ", running);
	assert(running < 4 * 1024);   /* two cheats on, one with a 1,296-character code */
	bb_cheats_close(&c);
	assert(heap_now == base);
	/* with the player's own entries a row map is kept (4 bytes a row): still far under the whole list */
	bb_cheats_open(&c, "gb", "big-game", cheat_reset, cheat_set, "romfs:/cheats/gb.bbc", key_big, 0);
	peak_reset();
	bb_cheats_enter(&c);
	assert(bb_cheats_count(&c) == BIG_ENTRIES && !strcmp(bb_cheats_label(&c, 2), "Big cheat 0"));   /* the two, hidden below */
	printf("with the player's own entries %zu B (peak %zu B)\n", heap_now - base, heap_peak - base);
	assert(heap_now - base < 80 * 1024 && heap_peak - base < 96 * 1024);
	bb_cheats_close(&c);
	assert(heap_now == base);
	/* the player's own file with a line past 2,048 bytes is read whole (or refused), never split into fields */
	char *own = malloc(200000);
	size_t n = (size_t)sprintf(own, "cheats = 2\ncheat0_desc = \"Long\"\ncheat0_code = \"");
	for (int i = 0; i < 3000; i++) n += (size_t)sprintf(own + n, "01%02X%04X+", i % 256, i);
	n += (size_t)sprintf(own + n, "01000000\"\ncheat1_desc = \"After\"\ncheat1_code = \"01020304\"\n");
	spit("sdmc:/3ds/BreadBox/cheats/gb/long-line.cht", (const unsigned char *)own, n);
	free(own);
	bb_cheats_open(&c, "gb", "long-line", cheat_reset, cheat_set, NULL, NULL, 0);
	assert(bb_cheats_count(&c) == 2 && !strcmp(bb_cheats_label(&c, 1), "After"));
	bb_cheats_close(&c);
}

/* Out of memory at any allocation of the screen: the whole list or none of the bundled rows (flagged), never part. */
static void oom(void)
{
	for (long k = 0; k < 40; k++) {
		bb_cheats c = {0};
		char id[32];
		snprintf(id, sizeof(id), "oom-%ld", k);   /* a game of its own: an earlier round may have kept a cheat on */
		bb_cheats_open(&c, "gb", id, cheat_reset, cheat_set, "romfs:/cheats/gb.bbc", key_big, 0);
		allocs = 0; fail_at = k;
		bb_cheats_enter(&c);
		bool toggled = bb_cheats_count(&c) == BIG_ENTRIES && bb_cheats_toggle(&c, 7);
		fail_at = -1;
		if (!(c.unavailable ? bb_cheats_count(&c) == 0 : bb_cheats_count(&c) == BIG_ENTRIES)) fprintf(stderr, "k=%ld unavailable=%d count=%u\n", k, c.unavailable, bb_cheats_count(&c));
		assert(c.unavailable ? bb_cheats_count(&c) == 0 : bb_cheats_count(&c) == BIG_ENTRIES);
		(void)toggled;
		bb_cheats_leave(&c);
		bb_cheats_close(&c);
	}
	/* and toggling with memory failing at each step leaves the row off (nothing half done) */
	for (long k = 0; k < 6; k++) {
		bb_cheats c = {0};
		char id[32];
		snprintf(id, sizeof(id), "oomt-%ld", k);
		bb_cheats_open(&c, "gb", id, cheat_reset, cheat_set, "romfs:/cheats/gb.bbc", key_big, 0);
		bb_cheats_enter(&c);
		allocs = 0; fail_at = k;
		bool ok = bb_cheats_toggle(&c, 3);
		fail_at = -1;
		assert(ok == bb_cheats_enabled(&c, 3));
		bb_cheats_close(&c);
	}
}

static void fold_test(void)
{
	const char *a = "Your Starting Pokemon Will Be Level 10 (Instead of Level 5) (Only Works When You Pick The MIDDLE Pokeball)";
	const char *b = "Your Starting Pokemon Will Be Level 20 (Instead of Level 5) (Only Works When You Pick The MIDDLE Pokeball)";
	const char *c = "Your Starting Pokemon Will Be Level 50 (Instead of Level 5) (Only Works When You Pick The MIDDLE Pokeball)";
	assert(!strncmp(bb_cheat_fold(b, a), "Be Level 20 (Instead", 20) && !strncmp(bb_cheat_fold(c, b), "Be Level 50 (Instead", 20));
	assert(strcmp(bb_cheat_fold(b, a), bb_cheat_fold(c, b)));   /* the rows read differently */
	assert(bb_cheat_fold("Infinite Lives", "Master Ball") == (const char *)"Infinite Lives" || !strcmp(bb_cheat_fold("Infinite Lives", "Master Ball"), "Infinite Lives"));
	assert(!strcmp(bb_cheat_fold("Same", "Same"), "Same") && !strcmp(bb_cheat_fold("Short", ""), "Short"));
	assert(!strcmp(bb_cheat_fold("A B C D E F G H", "A B C D E F X"), "E F G H"));   /* two words before the first difference */
}


/* A bundled cheat switched on and off (in any order, several) leaves the player's file as it was: the same bytes, or no file when there was none. */
static bool same_file(const char *path, const char *content, bool exists)
{
	struct stat st;
	if (stat(path, &st)) return !exists;
	if (!exists || (size_t)st.st_size != strlen(content)) return false;
	char got[1024] = "";
	slurp(path, (unsigned char *)got, sizeof(got) - 1);
	return !strcmp(got, content);
}
static void roundtrip(const char *label, const char *content, bool exists)
{
	static const unsigned orders[4][4] = {{1, 1, 9, 9}, {0, 1, 0, 1}, {0, 1, 1, 0}, {2, 0, 2, 0}};   /* bundled rows, in turn; 9: stop */
	const char *path = CHT "rt.cht";
	for (unsigned o = 0; o < 4; o++) {
		bb_cheats c = {0};
		remove(path);
		if (exists) spit(path, (const unsigned char *)content, strlen(content));
		bb_cheats_open(&c, "gba", "rt", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 20);
		bb_cheats_enter(&c);
		unsigned own = bb_cheats_count(&c) - 4;
		for (unsigned k = 0; k < 4 && orders[o][k] != 9; k++)
			if (!bb_cheats_toggle(&c, own + orders[o][k])) { fprintf(stderr, "%s, order %u, step %u refused: %s\n", label, o, k, bb_cheats_refusal(&c)); assert(0); }
		if (!same_file(path, content, exists)) fprintf(stderr, "%s, order %u: the file is not as it was\n", label, o);
		assert(same_file(path, content, exists));
		bb_cheats_close(&c);
	}
	remove(path);
}
static void bundled_roundtrip(void)
{
	roundtrip("no file", "", false);
	roundtrip("empty file", "", true);
	roundtrip("entries, no count line", "cheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\n", true);
	roundtrip("no final newline", "cheats = 1\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false", true);
	roundtrip("BOM, CRLF, comment on the count", "\xEF\xBB\xBF" "cheats = 1 # count\r\ncheat0_desc = \"A\"\r\ncheat0_code = \"32000010 0001\"\r\ncheat0_enable = \"false\" # off\r\n", true);
	roundtrip("count smaller than the entries", "cheats = 1\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\ncheat1_desc = \"B\"\ncheat1_code = \"32000010 0002\"\ncheat1_enable = false\ncheat2_desc = \"C\"\ncheat2_code = \"32000010 0003\"\ncheat2_enable = false\n", true);
	roundtrip("a gap in the numbers", "cheats = 5\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\ncheat4_desc = \"B\"\ncheat4_code = \"32000010 0002\"\ncheat4_enable = false\n", true);
}
/* out of memory while a bundled cheat is switched: whatever the file says is what the screen and the core have */
static unsigned enables_on(const char *path)
{
	char got[2048] = "";
	struct stat st;
	if (stat(path, &st)) return 0;
	slurp(path, (unsigned char *)got, sizeof(got) - 1);
	unsigned n = 0;
	for (const char *p = got; (p = strstr(p, "_enable = true")); p++) n++;
	return n;
}
static void bundled_oom(void)
{
	const char *path = CHT "rt2.cht";
	const char *own = "cheats = 1\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = true\n";
	for (int mode = 0; mode < 4; mode++) {   /* switching on, then off; one failing allocation, then all from it on */
		for (long k = 0; k < 160; k++) {
			bb_cheats c = {0};
			char before[2048] = "", after[2048] = "";
			remove(path);
			spit(path, (const unsigned char *)own, strlen(own));
			bb_cheats_open(&c, "gba", "rt2", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 20);
			bb_cheats_enter(&c);
			unsigned row = bb_cheats_count(&c) - 4 + 1;
			if (mode & 1) assert(bb_cheats_toggle(&c, row));   /* the failing one is the switch off */
			slurp(path, (unsigned char *)before, sizeof(before) - 1);
			fail_all = mode >= 2;
			allocs = 0; fail_at = k;
			bool ok = bb_cheats_toggle(&c, row);
			fail_at = -1; fail_all = false;
			slurp(path, (unsigned char *)after, sizeof(after) - 1);
			if (ok) assert(set_calls == enables_on(path));   /* the core has what the file says */
			else if (strcmp(before, after)) assert(!strncmp(bb_cheats_refusal(&c), "Could not apply", 15));   /* the file changed: said so */
			assert(bb_cheats_enabled(&c, row) == (enables_on(path) == 2));   /* the screen follows the file */
			bb_cheats_close(&c);
		}
	}
	remove(path);
}
/* switches and an added code in play, with the list open: nothing is let go of until the screen closes */
static void in_play(void)
{
	const char *path = CHT "play.cht";
	bb_cheats c = {0};
	remove(path);
	bb_cheats_open(&c, "gba", "play", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 20);
	size_t base = heap_now;
	bb_cheats_enter(&c);
	unsigned rows = bb_cheats_count(&c);
	assert(rows == 4 && heap_now > base);
	assert(bb_cheats_toggle(&c, 1) && bb_cheats_toggle(&c, 1));
	assert(bb_cheats_add(&c, "Mine", "32000010 0063") && bb_cheats_count(&c) == rows + 1);
	assert(bb_cheats_toggle(&c, 0) && bb_cheats_enabled(&c, 0));   /* the new one, now first */
	assert(bb_cheats_toggle(&c, 2) && bb_cheats_enabled(&c, 2) && bb_cheats_count(&c) == rows + 1 && !strcmp(bb_cheats_label(&c, 0), "Mine"));
	assert(heap_now > base);
	bb_cheats_leave(&c);
	assert(heap_now == base);   /* the screen closed: all of it given back */
	bb_cheats_close(&c);
	remove(path);
}
/* A file with no newline at the end, bundled switches and added codes in every order: lines are never joined, nothing added is lost. */
static void glue_orders(void)
{
	const char *path = CHT "glue.cht";
	const char *orig = "cheats = 1\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false";
	/* ops: 0 switch bundled row 0 (on or off), 1 add a code; every sequence of up to 5 ops that ends with all bundled off */
	for (unsigned code = 0; code < 243; code++) {
		unsigned ops[5], n = 5, on = 0, adds = 0, c0 = code;
		for (unsigned i = 0; i < 5; i++) { ops[i] = c0 % 3; c0 /= 3; }   /* 0 row 0, 1 row 1, 2 add */
		bool on0 = false, on1 = false, ok = true;
		for (unsigned i = 0; i < n; i++) { if (ops[i] == 0) on0 = !on0; else if (ops[i] == 1) on1 = !on1; else adds++; }
		(void)on; ok = !on0 && !on1 && adds >= 1;
		if (!ok) continue;
		bb_cheats c = {0};
		remove(path);
		spit(path, (const unsigned char *)orig, strlen(orig));
		bb_cheats_open(&c, "gba", "glue", cheat_reset, cheat_set, "romfs:/cheats/gba.bbc", key_axve, 20);
		bb_cheats_enter(&c);
		unsigned own = bb_cheats_count(&c) - 4, added = 0;
		for (unsigned i = 0; i < n; i++) {
			if (ops[i] == 2) { char nm[16]; snprintf(nm, sizeof(nm), "Mine%u", added++); assert(bb_cheats_add(&c, nm, "32000010 0063")); own++; }
			else assert(bb_cheats_toggle(&c, own + ops[i]));
		}
		char got[4096] = "";
		slurp(path, (unsigned char *)got, sizeof(got) - 1);
		for (const char *p = got; (p = strstr(p, "false")) && p[5] && p[5] != '\n'; p++) { fprintf(stderr, "code %u: lines joined: %s\n", code, got); assert(0); }
		assert(strstr(got, "cheat0_enable = false\n") && !strstr(got, "enable = false\"") );
		for (unsigned k = 0; k < added; k++) { char nm[40]; snprintf(nm, sizeof(nm), "_desc = \"Mine%u\"\n", k); if (!strstr(got, nm)) { fprintf(stderr, "code %u: added code %u lost: %s\n", code, k, got); assert(0); } }
		for (const char *p = got; *p; ) {   /* every line is a cheat line or the count */
			assert(!strncmp(p, "cheat", 5));
			const char *nl = strchr(p, '\n');
			assert(nl);
			p = nl + 1;
		}
		bb_cheats_close(&c);
	}
	remove(path);
}
int main(void)
{
	fold_test();
	mkdir("sdmc:", 0777); mkdir("sdmc:/3ds", 0777); mkdir("sdmc:/3ds/BreadBox", 0777);
	reader();
	damaged();
	list();
	big();
	oom();
	bundled_roundtrip();
	bundled_oom();
	in_play();
	glue_orders();
	puts("cheat lists: reader, damaged files, per-game list, heap ceilings PASS");
	return 0;
}
