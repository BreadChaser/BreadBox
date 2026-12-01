// Host test of save names: runs the real
// systems/ps1/saveid.c (and safefile.c) on fixture folders in a temp
// directory, against a stand-in library. A "launch" is what emu.c does:
// saveid_begin before loading, saveid_confirm with the disc serial after.
//
// "sdmc:/..." paths are plain relative folders here: the test chdirs into its
// temp directory, so PSX3D_SAVE_DIR is ./sdmc:/3ds/PSX3D/saves.
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include "3ds.h"
#include <string.h>
#include "app_paths.h"
#include "app_log.h"
#include "saveid.h"
#include "library.h"

// the stand-in library (library.c's public view)
static game_t lib[16];
static int nlib;
int library_count(void) { return nlib; }
const game_t *library_get(int i) { return i >= 0 && i < nlib ? &lib[i] : NULL; }
void log_printf(const char *fmt, ...)
{
	if (!getenv("SAVEID_TEST_LOG"))
		return;
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

/* the refusal's two signals (devcontrol.c, bb_pause.c) */
static int refusals_told, went_backs;
void dev_game_refused(const char *why) { (void)why; refusals_told++; }
void bb_continue_went_back(void) { went_backs++; }
/* SD errors at the end of a whole read: the next stream error check, or the next close, fails once */
static bool fail_ferror, fail_fclose;
static int test_ferror(FILE *f) { if (fail_ferror) { fail_ferror = false; return 1; } return ferror(f); }
static int test_fclose(FILE *f) { int r = fclose(f); if (fail_fclose) { fail_fclose = false; return EOF; } return r; }
/* memory card reads by the owner check (card_of_others), and the replay a refusal closes */
static int srm_opens, clips_closed;
static FILE *test_fopen(const char *path, const char *mode)
{
	size_t n = strlen(path);
	srm_opens += n > 4 && !strcmp(path + n - 4, ".srm");
	return fopen(path, mode);
}
void clip_close(void) { clips_closed++; }
/* the saves folder cannot be listed (an SD error opening it) */
static bool fail_opendir;
static DIR *test_opendir(const char *path) { if (fail_opendir) { errno = EIO; return NULL; } return opendir(path); }
/* a listing that fails part way (readdir: NULL with an error) */
static bool fail_readdir;
static struct dirent *test_readdir(DIR *d) { if (fail_readdir) { errno = EIO; return NULL; } return readdir(d); }
#define ferror test_ferror
#define fclose test_fclose
#define fopen test_fopen
#define opendir test_opendir
#define readdir test_readdir
#include "../../../systems/ps1/saveid.c"
#undef ferror
#undef fclose
#undef fopen
#undef opendir
#undef readdir
#include <signal.h>
#include <sys/resource.h>
#define TEST_TMPDIR_RMTREE
#include "../../common/test_tmpdir.h"

static int failures, checks;
static const char *ctx = "";
#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	printf("FAIL %s:%d: %s [%s]\n", __FILE__, __LINE__, #c, ctx); } } while (0)

#define SAVES PSX3D_SAVE_DIR

static void mkdirs(const char *path)
{
	char p[PATH_MAX];
	snprintf(p, sizeof(p), "%s", path);
	for (char *s = p + 1; *s; s++)
		if (*s == '/') {
			*s = 0;
			mkdir(p, 0777);
			*s = '/';
		}
	mkdir(p, 0777);
}

static void put(const char *path, const void *data, size_t n)
{
	char dir[PATH_MAX];
	snprintf(dir, sizeof(dir), "%s", path);
	*strrchr(dir, '/') = 0;
	mkdirs(dir);
	FILE *f = fopen(path, "wb");
	if (!f) {
		printf("cannot create %s\n", path);
		exit(2);
	}
	fwrite(data, 1, n, f);
	fclose(f);
}

static void put_text(const char *path, const char *text) { put(path, text, strlen(text)); }

// a disc data file of n bytes
static void disc(const char *path, size_t n)
{
	char *b = calloc(1, n ? n : 1);
	put(path, b, n);
	free(b);
}

// disc data file + cue sheet naming it
static void cue_disc(const char *cue, const char *bin_name, size_t n)
{
	char bin[PATH_MAX], text[PATH_MAX + 64];
	snprintf(bin, sizeof(bin), "%.*s%s", (int)(strrchr(cue, '/') + 1 - cue), cue, bin_name);
	disc(bin, n);
	snprintf(text, sizeof(text), "FILE \"%s\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n", bin_name);
	put_text(cue, text);
}

static bool exists(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0;
}

static long file_size(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static char *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	char *b = malloc(len + 1);
	*n = fread(b, 1, len, f);
	b[*n] = 0;
	fclose(f);
	return b;
}

static bool same_bytes(const char *path, const void *want, size_t n)
{
	size_t got;
	char *b = slurp(path, &got);
	bool ok = b && got == n && !memcmp(b, want, n);
	free(b);
	return ok;
}

// a 128 KiB memory card with saves under these product codes ("SLUS-00594")
static unsigned char cardbuf[128 * 1024];
static void card_with(const char *const *codes, int n, int seed)
{
	memset(cardbuf, 0, sizeof(cardbuf));
	memcpy(cardbuf, "MC", 2);
	for (int i = 1; i < 16; i++)
		cardbuf[128 * i] = 0xA0;
	for (int i = 0; i < n; i++) {
		unsigned char *e = cardbuf + 128 * (i + 1);
		e[0] = 0x51;
		snprintf((char *)e + 10, 21, "BA%sGAMEDATA", codes[i]);
	}
	for (size_t i = 128 * 16; i < sizeof(cardbuf); i++)
		cardbuf[i] = (unsigned char)(i * seed);
}

static void lib_clear(void)
{
	for (int i = 0; i < nlib; i++) {
		free(lib[i].title);
		free(lib[i].cover_key);
		for (int d = 0; d < lib[i].ndiscs; d++)
			free(lib[i].discs[d]);
	}
	memset(lib, 0, sizeof(lib));
	nlib = 0;
}

// a library game named key with these discs (what library.c makes: the
// cover key is disc 1's file name)
static game_t *lib_add(const char *key, int ndiscs, ...)
{
	game_t *g = &lib[nlib++];
	g->title = strdup(key);
	g->cover_key = strdup(key);
	va_list ap;
	va_start(ap, ndiscs);
	for (int d = 0; d < ndiscs; d++)
		g->discs[g->ndiscs++] = strdup(va_arg(ap, const char *));
	va_end(ap);
	return g;
}

// the playlist library_launch_path() writes for a multi-disc game: discs
// without "sdmc:" (the core takes "/x" as the SD card's x)
static const char *lib_m3u(const game_t *g)
{
	static char path[PATH_LEN];
	char text[4096] = "";
	snprintf(path, sizeof(path), PSX3D_DIR "/m3u/%s.m3u", g->cover_key);
	for (int d = 0; d < g->ndiscs; d++) {
		strcat(text, g->discs[d] + 5);
		strcat(text, "\n");
	}
	put_text(path, text);
	return path;
}

typedef struct { char begun[PATH_LEN], name[PATH_LEN]; bool changed, created; } launch_t;

// path started with save name base (library) or NULL (folder browser); serial
// as the core read it
static launch_t launch(const char *path, const char *base, const char *serial)
{
	launch_t l;
	saveid_begin(path, base, l.begun, sizeof(l.begun));
	snprintf(l.name, sizeof(l.name), "%s", l.begun);
	l.changed = saveid_confirm(serial, l.name, sizeof(l.name), &l.created);
	CHECK(l.changed == (strcmp(l.begun, l.name) != 0));
	return l;
}

static const game_t *lib_find(const char *key)
{
	for (int i = 0; i < nlib; i++)
		if (!strcmp(lib[i].cover_key, key))
			return &lib[i];
	return NULL;
}

// a library launch, as main.c does it
static launch_t lib_launch(const char *key, const char *serial)
{
	const game_t *g = lib_find(key);
	if (!g) {
		printf("no library game %s\n", key);
		exit(2);
	}
	return launch(g->ndiscs > 1 ? lib_m3u(g) : g->discs[0], g->cover_key, serial);
}

static void id_of(const char *name, rec_t *r) { rec_read(name, r); }

static void card_save(const char *name, int seed)
{
	char path[PATH_LEN];
	snprintf(path, sizeof(path), SAVES "/%s.srm", name);
	unsigned char *c = malloc(sizeof(cardbuf));
	for (size_t i = 0; i < sizeof(cardbuf); i++) c[i] = (unsigned char)(i * seed + 7);
	c[0] = 'M'; c[1] = 'C';
	put(path, c, sizeof(cardbuf));
	free(c);
}

static int count_ids(void)
{
	DIR *d = opendir(SAVES);
	int n = 0;
	struct dirent *de;
	while (d && (de = readdir(d)))
		n += strlen(de->d_name) > 3 && !strcmp(de->d_name + strlen(de->d_name) - 3, ".id");
	if (d)
		closedir(d);
	return n;
}

static void reset(void)
{
	lib_clear();
	if (system("rm -rf sdmc:"))
		exit(2);
	mkdirs(SAVES);
}

// ---------------------------------------------------------------- cases

// Same basename in different folders: Game A/game.bin and Game B/game.bin
static void reviewer(void)
{
	ctx = "reviewer";
	reset();
	cue_disc("sdmc:/roms/psx/Game A/game.cue", "game.bin", 1000);
	cue_disc("sdmc:/roms/psx/Game B/game.cue", "game.bin", 2000);
	lib_add("game", 1, "sdmc:/roms/psx/Game A/game.cue");
	lib_add("game", 1, "sdmc:/roms/psx/Game B/game.cue");

	launch_t a = lib_launch("game", "SLUS00001");
	CHECK(!strcmp(a.name, "game") && !a.created && !a.changed);
	CHECK(exists(SAVES "/game.id"));
	card_save("game", 3);
	size_t n;
	char *card_a = slurp(SAVES "/game.srm", &n);

	// B: same file name, other game -> its own saves, A's untouched
	game_t *gb = &lib[1];
	launch_t b = launch(gb->discs[0], gb->cover_key, "SLUS00002");
	CHECK(!strcmp(b.begun, "game"));               // not known before loading
	CHECK(!strcmp(b.name, "game [SLUS00002]") && b.created && b.changed);
	CHECK(same_bytes(SAVES "/game.srm", card_a, n));
	card_save(b.name, 5);
	CHECK(same_bytes(SAVES "/game.srm", card_a, n));

	// again: A keeps "game", B finds its name before loading
	a = lib_launch("game", "SLUS00001");
	CHECK(!strcmp(a.name, "game") && !a.changed && !a.created);
	b = launch(gb->discs[0], gb->cover_key, "SLUS00002");
	CHECK(!strcmp(b.begun, "game [SLUS00002]") && !b.changed && !b.created);

	// the folder browser agrees: the cue, and the bin itself
	a = launch("sdmc:/roms/psx/Game A/game.cue", NULL, "SLUS00001");
	CHECK(!strcmp(a.name, "game"));
	b = launch("sdmc:/roms/psx/Game B/game.cue", NULL, "SLUS00002");
	CHECK(!strcmp(b.begun, "game [SLUS00002]") && !strcmp(b.name, "game [SLUS00002]"));
	b = launch("sdmc:/roms/psx/Game B/game.bin", NULL, "SLUS00002");
	CHECK(!strcmp(b.name, "game [SLUS00002]") && !b.created);
	a = launch("sdmc:/roms/psx/Game A/game.bin", NULL, "SLUS00001");
	CHECK(!strcmp(a.name, "game"));

	// outside the library too (no library at all)
	lib_clear();
	b = launch("sdmc:/roms/psx/Game B/game.cue", NULL, "SLUS00002");
	CHECK(!strcmp(b.begun, "game [SLUS00002]") && !strcmp(b.name, "game [SLUS00002]"));
	a = launch("sdmc:/roms/psx/Game A/game.cue", NULL, "SLUS00001");
	CHECK(!strcmp(a.name, "game"));
	CHECK(same_bytes(SAVES "/game.srm", card_a, n));
	CHECK(count_ids() == 2);
	free(card_a);
}

// track01.bin / game.bin without a serial: told apart by size
static void generic_names(void)
{
	ctx = "generic";
	reset();
	disc("sdmc:/roms/one/track01.bin", 4000);
	disc("sdmc:/roms/two/track01.bin", 5000);
	disc("sdmc:/roms/copy/track01.bin", 4000);   // the first one, copied
	launch_t a = launch("sdmc:/roms/one/track01.bin", NULL, "SLUS99999");
	CHECK(!strcmp(a.name, "track01") && !a.created);
	launch_t b = launch("sdmc:/roms/two/track01.bin", NULL, "SLUS99999");
	CHECK(!strncmp(b.name, "track01 [", 9) && strlen(b.name) == strlen("track01 [12345678]") && b.created);
	launch_t c = launch("sdmc:/roms/copy/track01.bin", NULL, "SLUS99999");
	CHECK(!strcmp(c.name, "track01") && !c.created);   // same data: same game
	launch_t b2 = launch("sdmc:/roms/two/track01.bin", NULL, "");
	CHECK(!strcmp(b2.name, b.name) && !strcmp(b2.begun, b.name));
	// names made from the EXE are not serials
	launch_t d = launch("sdmc:/roms/two/track01.bin", NULL, "MAINEXE");
	CHECK(!strcmp(d.name, b.name));

	// three games: game.bin, three sizes, two with serials
	disc("sdmc:/x/1/game.bin", 100);
	disc("sdmc:/x/2/game.bin", 200);
	disc("sdmc:/x/3/game.bin", 300);
	launch_t g1 = launch("sdmc:/x/1/game.bin", NULL, "SCES00010");
	launch_t g2 = launch("sdmc:/x/2/game.bin", NULL, "SCES00020");
	launch_t g3 = launch("sdmc:/x/3/game.bin", NULL, "");
	CHECK(!strcmp(g1.name, "game") && !strcmp(g2.name, "game [SCES00020]") && !strncmp(g3.name, "game [", 6));
	CHECK(strcmp(g3.name, g2.name) && g3.created);
	CHECK(!strcmp(launch("sdmc:/x/3/game.bin", NULL, "").begun, g3.name));
	CHECK(!strcmp(launch("sdmc:/x/2/game.bin", NULL, "SCES00020").begun, g2.name));
	CHECK(!strcmp(launch("sdmc:/x/1/game.bin", NULL, "SCES00010").name, "game"));
}

// Saves from before .id files: the first game started with the name adopts
// them; with a twin in the library, the memory card decides
static void legacy(void)
{
	ctx = "legacy";
	reset();
	disc("sdmc:/roms/Legacy.bin", 700);
	const char *codes[] = { "SLUS-00010" };
	card_with(codes, 1, 9);
	put(SAVES "/Legacy.srm", cardbuf, sizeof(cardbuf));
	put_text(PSX3D_DIR "/states/Legacy.sta", "state");
	launch_t l = launch("sdmc:/roms/Legacy.bin", NULL, "SLUS00010");
	CHECK(!strcmp(l.name, "Legacy") && !l.created && !l.changed);
	CHECK(same_bytes(SAVES "/Legacy.srm", cardbuf, sizeof(cardbuf)));
	rec_t r;
	id_of("Legacy", &r);
	CHECK(r.ok && r.size == 700 && !strcmp(r.first, "SLUS00010") && rec_has(&r, "SLUS00010"));
	CHECK(!strcmp(r.disc, "/roms/legacy.bin"));

	// the common case: unique name, card of another serial, no twin -> adopted
	disc("sdmc:/roms/Solo.bin", 701);
	const char *other[] = { "SLUS-00999" };
	card_with(other, 1, 4);
	put(SAVES "/Solo.srm", cardbuf, sizeof(cardbuf));
	CHECK(!strcmp(launch("sdmc:/roms/Solo.bin", NULL, "SLUS00011").name, "Solo"));
	CHECK(same_bytes(SAVES "/Solo.srm", cardbuf, sizeof(cardbuf)));

	// twins, card says A: B started first gets its own name, A then adopts
	reset();
	cue_disc("sdmc:/roms/A/dup.cue", "dup.bin", 800);
	cue_disc("sdmc:/roms/B/dup.cue", "dup.bin", 900);
	lib_add("dup", 1, "sdmc:/roms/A/dup.cue");
	lib_add("dup", 1, "sdmc:/roms/B/dup.cue");
	const char *a_codes[] = { "SLUS-00020", "SLUS-00020" };
	card_with(a_codes, 2, 2);
	put(SAVES "/dup.srm", cardbuf, sizeof(cardbuf));
	launch_t b = launch(lib[1].discs[0], "dup", "SLUS00021");
	CHECK(!strcmp(b.name, "dup [SLUS00021]") && b.created);
	CHECK(!exists(SAVES "/dup.id"));
	launch_t a = launch(lib[0].discs[0], "dup", "SLUS00020");
	CHECK(!strcmp(a.name, "dup") && !a.created);
	CHECK(same_bytes(SAVES "/dup.srm", cardbuf, sizeof(cardbuf)));
	CHECK(!strcmp(launch(lib[1].discs[0], "dup", "SLUS00021").begun, "dup [SLUS00021]"));

	// twins, card holds both games' saves: the first one started adopts
	reset();
	cue_disc("sdmc:/roms/A/dup.cue", "dup.bin", 800);
	cue_disc("sdmc:/roms/B/dup.cue", "dup.bin", 900);
	lib_add("dup", 1, "sdmc:/roms/A/dup.cue");
	lib_add("dup", 1, "sdmc:/roms/B/dup.cue");
	const char *both[] = { "SLUS-00020", "SLUS-00021" };
	card_with(both, 2, 2);
	put(SAVES "/dup.srm", cardbuf, sizeof(cardbuf));
	b = launch(lib[1].discs[0], "dup", "SLUS00021");
	CHECK(!strcmp(b.name, "dup"));
	a = launch(lib[0].discs[0], "dup", "SLUS00020");
	CHECK(!strcmp(a.name, "dup [SLUS00020]") && a.created);

	// twins, empty card / no card / states only: the first one adopts
	reset();
	cue_disc("sdmc:/roms/A/dup.cue", "dup.bin", 800);
	cue_disc("sdmc:/roms/B/dup.cue", "dup.bin", 900);
	lib_add("dup", 1, "sdmc:/roms/A/dup.cue");
	lib_add("dup", 1, "sdmc:/roms/B/dup.cue");
	card_with(NULL, 0, 2);
	put(SAVES "/dup.srm", cardbuf, sizeof(cardbuf));
	CHECK(!strcmp(launch(lib[1].discs[0], "dup", "SLUS00021").name, "dup"));
	CHECK(!strcmp(launch(lib[0].discs[0], "dup", "SLUS00020").name, "dup [SLUS00020]"));

	// twins, card of a third game only: B gets its own name, A (the last one
	// without a name) still adopts
	reset();
	cue_disc("sdmc:/roms/A/dup.cue", "dup.bin", 800);
	cue_disc("sdmc:/roms/B/dup.cue", "dup.bin", 900);
	lib_add("dup", 1, "sdmc:/roms/A/dup.cue");
	lib_add("dup", 1, "sdmc:/roms/B/dup.cue");
	const char *third[] = { "SLUS-00777" };
	card_with(third, 1, 2);
	put(SAVES "/dup.srm", cardbuf, sizeof(cardbuf));
	CHECK(!strcmp(launch(lib[1].discs[0], "dup", "SLUS00021").name, "dup [SLUS00021]"));
	CHECK(!strcmp(launch(lib[0].discs[0], "dup", "SLUS00020").name, "dup"));
	CHECK(same_bytes(SAVES "/dup.srm", cardbuf, sizeof(cardbuf)));

	// file names differing in case only are the same save name (FAT)
	reset();
	cue_disc("sdmc:/roms/A/Case.cue", "Case.bin", 800);
	cue_disc("sdmc:/roms/B/case.cue", "case.bin", 900);
	lib_add("Case", 1, "sdmc:/roms/A/Case.cue");
	lib_add("case", 1, "sdmc:/roms/B/case.cue");
	card_with(a_codes, 2, 2);
	put(SAVES "/Case.srm", cardbuf, sizeof(cardbuf));
	put(SAVES "/case.srm", cardbuf, sizeof(cardbuf));   // one file on FAT
	CHECK(!strcmp(launch(lib[1].discs[0], "case", "SLUS00021").name, "case [SLUS00021]"));
	CHECK(!strcmp(launch(lib[0].discs[0], "Case", "SLUS00020").name, "Case"));

	// a damaged / wrong-size card is no evidence: adopted
	reset();
	cue_disc("sdmc:/roms/A/dup.cue", "dup.bin", 800);
	cue_disc("sdmc:/roms/B/dup.cue", "dup.bin", 900);
	lib_add("dup", 1, "sdmc:/roms/A/dup.cue");
	lib_add("dup", 1, "sdmc:/roms/B/dup.cue");
	card_with(a_codes, 2, 2);
	put(SAVES "/dup.srm", cardbuf, 5000);
	CHECK(!strcmp(launch(lib[1].discs[0], "dup", "SLUS00021").name, "dup"));
}

// renaming: a new file name is a new (empty) save name, the old files stay;
// taking another game's name is a collision
static void renamed(void)
{
	ctx = "renamed";
	reset();
	disc("sdmc:/roms/Old Name.bin", 1234);
	CHECK(!strcmp(launch("sdmc:/roms/Old Name.bin", NULL, "SLUS00100").name, "Old Name"));
	card_save("Old Name", 2);
	if (rename("sdmc:/roms/Old Name.bin", "sdmc:/roms/New Name.bin"))
		exit(2);
	CHECK(!strcmp(launch("sdmc:/roms/New Name.bin", NULL, "SLUS00100").name, "New Name"));
	CHECK(exists(SAVES "/Old Name.srm") && exists(SAVES "/Old Name.id"));
	// another game renamed to "Old Name"
	disc("sdmc:/roms/other/Old Name.bin", 4321);
	launch_t o = launch("sdmc:/roms/other/Old Name.bin", NULL, "SLUS00200");
	CHECK(!strcmp(o.name, "Old Name [SLUS00200]") && o.created);
	// the first one renamed back: still the owner
	if (rename("sdmc:/roms/New Name.bin", "sdmc:/roms/Old Name.bin"))
		exit(2);
	CHECK(!strcmp(launch("sdmc:/roms/Old Name.bin", NULL, "SLUS00100").name, "Old Name"));
	// FAT ignores case: "old name.bin" is the same save name
	disc("sdmc:/roms/lower/old name.bin", 1234);
	CHECK(!strcmp(launch("sdmc:/roms/lower/old name.bin", NULL, "SLUS00100").name, "old name"));
}

// moved and converted games keep their saves
static void moved(void)
{
	ctx = "moved";
	reset();
	cue_disc("sdmc:/roms/here/Moving.cue", "Moving.bin", 3000);
	CHECK(!strcmp(launch("sdmc:/roms/here/Moving.cue", NULL, "SLES01000").name, "Moving"));
	disc("sdmc:/roms/there/deeper/Moving.bin", 3000);
	CHECK(!strcmp(launch("sdmc:/roms/there/deeper/Moving.bin", NULL, "SLES01000").name, "Moving"));
	// converted to .chd (other size, same serial)
	disc("sdmc:/roms/chd/Moving.chd", 1700);
	launch_t c = launch("sdmc:/roms/chd/Moving.chd", NULL, "SLES01000");
	CHECK(!strcmp(c.name, "Moving") && !c.created);
	// converted, but a different game (other serial)
	disc("sdmc:/roms/fake/Moving.chd", 1800);
	c = launch("sdmc:/roms/fake/Moving.chd", NULL, "SLES02000");
	CHECK(!strcmp(c.name, "Moving [SLES02000]") && c.created);
	// same size, other disc 1 serial: another game
	disc("sdmc:/roms/same/Moving.bin", 3000);
	c = launch("sdmc:/roms/same/Moving.bin", NULL, "SLES03000");
	CHECK(!strcmp(c.name, "Moving [SLES03000]") && c.created);
	rec_t r;
	id_of("Moving", &r);
	CHECK(r.size == 3000 && !strcmp(r.disc, "/roms/here/moving.bin"));
}

// discs of one game share disc 1's name: library playlist, browser disc 2
static void multi_disc(void)
{
	ctx = "multi-disc";
	reset();
	cue_disc("sdmc:/roms/Epic/CD1/Epic (USA) (Disc 1).cue", "Epic (USA) (Disc 1).bin", 6000);
	cue_disc("sdmc:/roms/Epic/CD2/Epic (USA) (Disc 2).cue", "Epic (USA) (Disc 2).bin", 6100);
	lib_add("Epic (USA) (Disc 1)", 2, "sdmc:/roms/Epic/CD1/Epic (USA) (Disc 1).cue",
		"sdmc:/roms/Epic/CD2/Epic (USA) (Disc 2).cue");
	// disc 2 from the browser first
	launch_t d2 = launch("sdmc:/roms/Epic/CD2/Epic (USA) (Disc 2).cue", NULL, "SLUS00402");
	CHECK(!strcmp(d2.name, "Epic (USA) (Disc 1)") && !d2.created);
	rec_t r;
	id_of("Epic (USA) (Disc 1)", &r);
	CHECK(r.size == 6000 && !r.first[0] && rec_has(&r, "SLUS00402"));
	// the library (playlist, disc 1)
	launch_t l = lib_launch("Epic (USA) (Disc 1)", "SLUS00401");
	CHECK(!strcmp(l.name, "Epic (USA) (Disc 1)") && !l.created);
	id_of("Epic (USA) (Disc 1)", &r);
	CHECK(!strcmp(r.first, "SLUS00401") && rec_has(&r, "SLUS00401") && rec_has(&r, "SLUS00402"));
	CHECK(!strcmp(launch("sdmc:/roms/Epic/CD1/Epic (USA) (Disc 1).cue", NULL, "SLUS00401").name, "Epic (USA) (Disc 1)"));
	CHECK(!strcmp(launch("sdmc:/roms/Epic/CD2/Epic (USA) (Disc 2).bin", NULL, "SLUS00402").name, "Epic (USA) (Disc 1)"));
	CHECK(count_ids() == 1);

	// a playlist game: its discs from the browser use the playlist's name
	put_text("sdmc:/roms/FF/Fantasy.m3u", "CD1/Fantasy (Disc 1).cue\nCD2/Fantasy (Disc 2).cue\n");
	cue_disc("sdmc:/roms/FF/CD1/Fantasy (Disc 1).cue", "Fantasy (Disc 1).bin", 7000);
	cue_disc("sdmc:/roms/FF/CD2/Fantasy (Disc 2).cue", "Fantasy (Disc 2).bin", 7100);
	lib_add("Fantasy", 1, "sdmc:/roms/FF/Fantasy.m3u");
	CHECK(!strcmp(lib_launch("Fantasy", "SCUS94163").name, "Fantasy"));
	CHECK(!strcmp(launch("sdmc:/roms/FF/CD2/Fantasy (Disc 2).cue", NULL, "SCUS94164").name, "Fantasy"));
	CHECK(!strcmp(launch("sdmc:/roms/FF/CD1/Fantasy (Disc 1).cue", NULL, "SCUS94163").name, "Fantasy"));
	CHECK(!strcmp(launch("sdmc:/roms/FF/Fantasy.m3u", NULL, "SCUS94163").name, "Fantasy"));

	// outside the library: disc 2 next to its disc 1
	lib_clear();
	disc("sdmc:/loose/Saga (Disc 1).bin", 500);
	disc("sdmc:/loose/Saga (Disc 2).bin", 510);
	disc("sdmc:/loose/Lone (Disc 2).bin", 520);   // no disc 1 here
	CHECK(!strcmp(launch("sdmc:/loose/Saga (Disc 2).bin", NULL, "SLES00002").name, "Saga (Disc 1)"));
	CHECK(!strcmp(launch("sdmc:/loose/Saga (Disc 1).bin", NULL, "SLES00001").name, "Saga (Disc 1)"));
	CHECK(!strcmp(launch("sdmc:/loose/Lone (Disc 2).bin", NULL, "SLES00003").name, "Lone (Disc 2)"));

	// two editions with the same disc names in different folders
	cue_disc("sdmc:/ed/A/Twin (Disc 1).cue", "Twin (Disc 1).bin", 900);
	cue_disc("sdmc:/ed/A/Twin (Disc 2).cue", "Twin (Disc 2).bin", 901);
	cue_disc("sdmc:/ed/B/Twin (Disc 1).cue", "Twin (Disc 1).bin", 950);
	cue_disc("sdmc:/ed/B/Twin (Disc 2).cue", "Twin (Disc 2).bin", 951);
	lib_add("Twin (Disc 1)", 2, "sdmc:/ed/A/Twin (Disc 1).cue", "sdmc:/ed/A/Twin (Disc 2).cue");
	lib_add("Twin (Disc 1)", 2, "sdmc:/ed/B/Twin (Disc 1).cue", "sdmc:/ed/B/Twin (Disc 2).cue");
	CHECK(!strcmp(launch(lib_m3u(&lib[0]), "Twin (Disc 1)", "SLUS01001").name, "Twin (Disc 1)"));
	launch_t e = launch(lib_m3u(&lib[1]), "Twin (Disc 1)", "SLES01001");
	CHECK(!strcmp(e.name, "Twin (Disc 1) [SLES01001]") && e.created);
	CHECK(!strcmp(launch("sdmc:/ed/B/Twin (Disc 2).cue", NULL, "SLES01002").name, "Twin (Disc 1) [SLES01001]"));
	CHECK(!strcmp(launch("sdmc:/ed/A/Twin (Disc 2).cue", NULL, "SLUS01002").name, "Twin (Disc 1)"));
}

// Finding 02 (harsh review round 3): an owner record that is there but cannot be read whole (an SD error, a
// written record cut off) is unreadable, never "absent": nothing is claimed or written, and the start is refused.
static char *file_bytes(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	static char buf[4096];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;
	return buf;
}
static void short_reads(void)
{
	ctx = "short reads";
	reset();
	disc("sdmc:/r/Short.bin", 70);
	// a genuinely missing record (first launch: no record, no .bak, no .tmp) is silent: the record is made
	refusals_told = went_backs = 0;
	launch_t l = launch("sdmc:/r/Short.bin", NULL, "SLUS00070");
	CHECK(!saveid_unreadable && !strcmp(l.name, "Short") && exists(SAVES "/Short.id") && !refusals_told && !went_backs);
	char whole[512];
	snprintf(whole, sizeof(whole), "%s", file_bytes(SAVES "/Short.id"));
	size_t n_whole = strlen(whole);
	CHECK(n_whole > 60);
	// Astra's repro (owner-repro.c): every cut of the record our writer made, from 0 bytes (empty) through the
	// first line only up to one byte short, is unreadable: another serial never rewrites it or gets a name, the
	// start is refused (before loading and after), and nothing is renamed, promoted or removed
	for (size_t n = 0; n < n_whole; n++) {
		put(SAVES "/Short.id", whole, n);
		CHECK(!saveid_preflight("sdmc:/r/Short.bin", NULL));
		refusals_told = went_backs = 0;
		l = launch("sdmc:/r/Short.bin", NULL, "SLUS00072");
		bool ok = saveid_unreadable && l.changed && !l.created && !strcmp(l.name, "Short [?]") &&
			refusals_told == 1 && went_backs == 1 && same_bytes(SAVES "/Short.id", whole, n) &&
			!exists(SAVES "/Short [SLUS00072].id") && !exists(SAVES "/Short.id.bak") && !exists(SAVES "/Short.id.tmp");
		CHECK(ok);
		if (!ok)
			printf("  cut at %zu bytes\n", n);
	}
	// the preflight's reading is the launch's: one read, the same decision
	put_text(SAVES "/Short.id", whole);
	CHECK(saveid_preflight("sdmc:/r/Short.bin", NULL));
	char begun[PATH_LEN];
	saveid_begin("sdmc:/r/Short.bin", NULL, begun, sizeof(begun));
	CHECK(!strcmp(begun, "Short") && !saveid_unreadable);
	CHECK(saveid_preflight("sdmc:/r/Short.bin", NULL));   // kept for this path only
	disc("sdmc:/r/Other.bin", 75);
	saveid_begin("sdmc:/r/Other.bin", NULL, begun, sizeof(begun));
	CHECK(!strcmp(begun, "Other"));
	// the whole record read, then a stream error or a close error: unreadable
	fail_ferror = true;
	CHECK(!saveid_preflight("sdmc:/r/Short.bin", NULL) && !fail_ferror);
	fail_fclose = true;
	CHECK(!saveid_preflight("sdmc:/r/Short.bin", NULL) && !fail_fclose);
	CHECK(saveid_preflight("sdmc:/r/Short.bin", NULL));
	// backup-only and cut, a pending .tmp beside it: refused, and nothing is promoted, renamed or deleted
	if (remove(SAVES "/Short.id")) exit(2);
	put(SAVES "/Short.id.bak", whole, 30);
	put_text(SAVES "/Short.id.tmp", "old pending file");
	CHECK(!saveid_preflight("sdmc:/r/Short.bin", NULL));
	l = launch("sdmc:/r/Short.bin", NULL, "SLUS00072");
	CHECK(saveid_unreadable && !strcmp(l.name, "Short [?]") && !exists(SAVES "/Short.id") &&
		same_bytes(SAVES "/Short.id.bak", whole, 30) && same_bytes(SAVES "/Short.id.tmp", "old pending file", 16));
	// a complete .bak with the record gone: put in place as trunk's recovery does (renamed, its .tmp removed)
	put_text(SAVES "/Short.id.bak", whole);
	CHECK(saveid_preflight("sdmc:/r/Short.bin", NULL) && same_bytes(SAVES "/Short.id", whole, n_whole) &&
		!exists(SAVES "/Short.id.bak") && !exists(SAVES "/Short.id.tmp"));
	l = launch("sdmc:/r/Short.bin", NULL, "SLUS00070");
	CHECK(!saveid_unreadable && !strcmp(l.name, "Short") && same_bytes(SAVES "/Short.id", whole, n_whole));
	// a .tmp alone (no record, no .bak), cut or complete: never read, as trunk (no owner: the base is claimed)
	if (remove(SAVES "/Short.id") || (exists(SAVES "/Short.id.bak") && remove(SAVES "/Short.id.bak"))) exit(2);
	put(SAVES "/Short.id.tmp", whole, 12);
	l = launch("sdmc:/r/Short.bin", NULL, "SLUS00070");
	CHECK(!saveid_unreadable && !strcmp(l.name, "Short") && same_bytes(SAVES "/Short.id", whole, n_whole));
	if (remove(SAVES "/Short.id")) exit(2);
	put_text(SAVES "/Short.id.tmp", whole);
	l = launch("sdmc:/r/Short.bin", NULL, "SLUS00070");
	CHECK(!saveid_unreadable && !strcmp(l.name, "Short") && same_bytes(SAVES "/Short.id", whole, n_whole));
	// a record cut after its serial lines (no "disc=" end), another serial: not rewritten, no new owner
	const char *cut = "# BreadBox: the game these saves belong to\nversion=1\nsize=999\nfirst=SLUS00070\n";
	put_text(SAVES "/Short.id", cut);
	l = launch("sdmc:/r/Short.bin", NULL, "SLUS00071");
	CHECK(saveid_unreadable && !strcmp(l.name, "Short [?]") && !l.created);
	CHECK(!strcmp(file_bytes(SAVES "/Short.id"), cut) && !exists(SAVES "/Short [SLUS00071].id"));
	// a stream error: the record is a directory (reads fail with EISDIR)
	if (remove(SAVES "/Short.id") || mkdir(SAVES "/Short.id", 0700)) exit(2);
	launch("sdmc:/r/Short.bin", NULL, "SLUS00071");
	CHECK(saveid_unreadable && !exists(SAVES "/Short [SLUS00071].id"));
	rmdir(SAVES "/Short.id");
	// an open error other than "no such file"
	put_text(SAVES "/Short.id", cut);
	chmod(SAVES "/Short.id", 0);
	if (access(SAVES "/Short.id", R_OK) != 0) {
		CHECK(!saveid_preflight("sdmc:/r/Short.bin", NULL));
		launch("sdmc:/r/Short.bin", NULL, "SLUS00071");
		CHECK(saveid_unreadable && !exists(SAVES "/Short [SLUS00071].id"));
	}
	chmod(SAVES "/Short.id", 0600);
	// once it reads again: decided as before
	put_text(SAVES "/Short.id", whole);
	l = launch("sdmc:/r/Short.bin", NULL, "SLUS00070");
	CHECK(!saveid_unreadable && !strcmp(l.name, "Short"));
	// an unreadable alias record that may be ours, found by size before loading: refused before loading
	disc("sdmc:/r/a/Alias.bin", 80);
	disc("sdmc:/r/b/Alias.bin", 81);
	CHECK(!strcmp(launch("sdmc:/r/a/Alias.bin", NULL, "SLUS00080").name, "Alias"));
	put_text(SAVES "/Alias [SLUS00081].id", "# BreadBox: the game these saves belong to\nversion=1\n");
	CHECK(saveid_preflight("sdmc:/r/b/Alias.bin", NULL));   // passed over by size (trunk reads no size in it)
	l = launch("sdmc:/r/b/Alias.bin", NULL, "SLUS00081");
	CHECK(saveid_unreadable && !strcmp(l.name, "Alias [?]") && !exists(SAVES "/Alias [SLUS00081]-2.id"));
	// one only the serial names (same size, another disc 1 serial: read after loading): refused there, not
	// skipped as another game's; the refusal is told to a remote load and to the menus
	disc("sdmc:/r/c/Same.bin", 90);
	disc("sdmc:/r/d/Same.bin", 90);
	CHECK(!strcmp(launch("sdmc:/r/c/Same.bin", NULL, "SLUS00090").name, "Same"));
	put_text(SAVES "/Same [SLUS00091].id", "# BreadBox: the game these saves belong to\nversion=1\n");
	CHECK(saveid_preflight("sdmc:/r/d/Same.bin", NULL));   // the serial is not known before loading
	refusals_told = went_backs = 0;
	l = launch("sdmc:/r/d/Same.bin", NULL, "SLUS00091");
	CHECK(saveid_unreadable && !strcmp(l.name, "Same [?]") && refusals_told == 1 && went_backs == 1 &&
		!exists(SAVES "/Same [SLUS00091]-2.id") && file_size(SAVES "/Same [SLUS00091].id") == 53);
}

// Second review (ps1-owner-2, owner-review.c): with no base record and a library twin, the legacy rule reads the
// memory card; every other name is read first, including a family with only a cut .id.tmp or a malformed .id, and
// one that cannot be read refuses before the card is opened. Only the writers' own form is a record.
/* a record far bigger than any writer makes (256 MiB hung the start): refused like a cut one, and never read whole */
static size_t rchar_now(void)
{
	FILE *f = fopen("/proc/self/io", "r");
	char l[128];
	size_t v = 0;
	while (f && fgets(l, sizeof(l), f))
		if (sscanf(l, "rchar: %zu", &v) == 1)
			break;
	if (f)
		fclose(f);
	return v;
}
static void oversize_record(void)
{
	ctx = "oversize record";
	reset();
	disc("sdmc:/r/Big.bin", 70);
	launch_t l = launch("sdmc:/r/Big.bin", NULL, "SLUS00070");
	CHECK(!strcmp(l.name, "Big") && exists(SAVES "/Big.id"));
	put_text(SAVES "/Big.srm", "player save");
	if (truncate(SAVES "/Big.id", 8 << 20)) exit(2);
	size_t before = rchar_now();
	CHECK(!saveid_preflight("sdmc:/r/Big.bin", NULL));
	refusals_told = went_backs = 0;
	l = launch("sdmc:/r/Big.bin", NULL, "SLUS00070");
	CHECK(saveid_unreadable && refusals_told == 1 && went_backs == 1);
	CHECK(rchar_now() - before < 256 * 1024);
	CHECK(file_size(SAVES "/Big.id") == 8 << 20 && same_bytes(SAVES "/Big.srm", "player save", 11) && !exists(SAVES "/Big.id.bad"));
}

static void legacy_twins(void)
{
	ctx = "legacy twins";
	reset();
	const char *path = "sdmc:/roms/A/Twin.bin", *other = "sdmc:/roms/B/Twin.bin";
	disc(path, 90);
	disc(other, 91);
	lib_add("Twin", 1, path);
	lib_add("Twin", 1, other);
	const char *codes[] = { "SLUS-00092" };
	card_with(codes, 1, 1);
	put(SAVES "/Twin.srm", cardbuf, sizeof(cardbuf));
	const char *cut = "# BreadBox: the game these saves belong to\nversion=1\n";
	// trunk's rule unchanged: the names are counted by their .id only and no alias record is read here, so a cut
	// .id.tmp is not a name; the card decides (another game's saves only): an own name
	put_text(SAVES "/Twin [SLUS00093].id.tmp", cut);
	CHECK(saveid_preflight(path, "Twin"));   // the serial is not known before loading
	srm_opens = clips_closed = 0;
	launch_t l = launch(path, "Twin", "SLUS00091");
	CHECK(!saveid_unreadable && !strcmp(l.name, "Twin [SLUS00091]") && srm_opens == 1 && !exists(SAVES "/Twin.id"));
	// the listing of the saves folder fails: refused after loading, before the card is opened, nothing written
	reset();
	disc(path, 90); disc(other, 91); lib_add("Twin", 1, path); lib_add("Twin", 1, other);
	put(SAVES "/Twin.srm", cardbuf, sizeof(cardbuf));
	srm_opens = 0;
	saveid_begin(path, "Twin", l.begun, sizeof(l.begun));
	fail_opendir = true;
	snprintf(l.name, sizeof(l.name), "%s", l.begun);
	saveid_confirm("SLUS00091", l.name, sizeof(l.name), &l.created);
	fail_opendir = false;
	CHECK(saveid_unreadable && !strcmp(l.name, "Twin [?]") && !srm_opens && count_ids() == 0);
	// the same with a listing that fails part way
	srm_opens = 0;
	saveid_begin(path, "Twin", l.begun, sizeof(l.begun));
	fail_readdir = true;
	snprintf(l.name, sizeof(l.name), "%s", l.begun);
	saveid_confirm("SLUS00091", l.name, sizeof(l.name), &l.created);
	fail_readdir = false;
	CHECK(saveid_unreadable && !strcmp(l.name, "Twin [?]") && !srm_opens && count_ids() == 0);
	lib_clear();
	// the writers' own form only
	static const char *const forms[] = {
		"# Fake: the game these saves belong to\nversion=garbage\ndisc=\n",
		"# Fake: the game these saves belong to\nversion=1\nsize=1\ndisc=x\n",
		"# BreadBox: the game these saves belong to\nversion=2\nsize=1\ndisc=x\n",
		"# BreadBox: the game these saves belong to\nversion=1\nsize=1\nowner=me\ndisc=x\n",
		"# BreadBox: the game these saves belong to\nversion=1\nsize=1\nserial=SLUS00001\nfirst=SLUS00001\ndisc=x\n",
		"# BreadBox: the game these saves belong to\nversion=1\nsize=x1\ndisc=x\n",
		"# BreadBox: the game these saves belong to\nversion=1\nsize=1\ndisc=x\nsize=2\n",
		"# BreadBox: the game these saves belong to\nversion=1\nsize=1\nserial=SLUS-0001\ndisc=x\n",
	};
	disc("sdmc:/roms/Form.bin", 300);
	for (unsigned i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
		put_text(SAVES "/Form.id", forms[i]);
		CHECK(!saveid_preflight("sdmc:/roms/Form.bin", NULL));
		l = launch("sdmc:/roms/Form.bin", NULL, "SLUS00093");
		CHECK(saveid_unreadable && !strcmp(file_bytes(SAVES "/Form.id"), forms[i]));
		if (!saveid_unreadable) printf("  form %u read\n", i);
	}
	put_text(SAVES "/Form.id", "# PSX3D: the game these saves belong to\nversion=1\nsize=300\nfirst=SLUS00093\nserial=SLUS00093\ndisc=r/form.bin\n");
	CHECK(saveid_preflight("sdmc:/roms/Form.bin", NULL) && !strcmp(launch("sdmc:/roms/Form.bin", NULL, "SLUS00093").name, "Form"));
}

// B1B-OWNER-TABLE.md, row by row: each row's fixture, the outcome, the memory card reads, records untouched on refusal
static char rec_buf[4][512];
static const char *rec(int k, long long size, const char *first, const char *serial, const char *disc_path)
{
	char *o = rec_buf[k];
	int n = snprintf(o, 512, "# BreadBox: the game these saves belong to\nversion=1\nsize=%lld\n", size);
	if (first) n += snprintf(o + n, 512 - n, "first=%s\n", first);
	if (serial) n += snprintf(o + n, 512 - n, "serial=%s\n", serial);
	n += snprintf(o + n, 512 - n, "disc=");
	for (const char *c = disc_path; *c && n < 510; c++) o[n++] = (char)tolower((unsigned char)*c);   // as the writer: norm
	snprintf(o + n, 512 - n, "\n");
	return o;
}
static const char *const CUT = "# BreadBox: the game these saves belong to\nversion=1\n";
static void card_of(const char *name, const char *code)
{
	const char *codes[] = { code };
	card_with(codes, 1, 1);
	char p[PATH_MAX];
	snprintf(p, sizeof(p), SAVES "/%s.srm", name);
	put(p, cardbuf, sizeof(cardbuf));
}
typedef enum { STARTS, REFUSED_BEFORE, REFUSED_AFTER } verdict_t;
static void row(int n, const char *path, const char *base, const char *serial, verdict_t want, const char *name, int card_reads)
{
	static char what[32];   // ctx outlives the call (later checks print it)
	snprintf(what, sizeof(what), "table row %d", n);
	ctx = what;
	int ids_before = count_ids();
	bool pre = saveid_preflight(path, base);
	srm_opens = clips_closed = 0;
	launch_t l = launch(path, base, serial);
	bool ok = pre == (want != REFUSED_BEFORE) && saveid_unreadable == (want != STARTS) && srm_opens == card_reads &&
		clips_closed == (want == STARTS ? 0 : 1) &&   // a refused replay is closed
		(want == STARTS ? !strcmp(l.name, name) : count_ids() == ids_before);
	CHECK(ok);
	if (!ok)
		printf("  row %d: preflight %d refused %d card reads %d name %s\n", n, pre, saveid_unreadable, srm_opens, l.name);
}
static void decision_table(void)
{
	reset();
	// 1: base present but not complete and valid (cut; a leading zero no writer makes): refused before loading
	disc("sdmc:/t/1/T1.bin", 10);
	put_text(SAVES "/T1.id", CUT);
	row(1, "sdmc:/t/1/T1.bin", NULL, "SLUS00011", REFUSED_BEFORE, NULL, 0);
	put_text(SAVES "/T1.id", "# BreadBox: the game these saves belong to\nversion=1\nsize=0300\nfirst=SLUS00011\nserial=SLUS00011\ndisc=t/1/t1.bin\n");
	row(1, "sdmc:/t/1/T1.bin", NULL, "SLUS00011", REFUSED_BEFORE, NULL, 0);
	// 2: no record (and no library twin): the base is claimed, as trunk
	disc("sdmc:/t/2/T2.bin", 20);
	put_text(SAVES "/T2 [SLUS00099].id.tmp", CUT);   // never read
	row(2, "sdmc:/t/2/T2.bin", NULL, "SLUS00021", STARTS, "T2", 0);
	// 3: record gone, a complete .bak: it is the record (read in place; the claim renames it in place, trunk's end)
	disc("sdmc:/t/3/T3.bin", 30);
	put_text(SAVES "/T3.id.bak", rec(0, 30, "SLUS00031", "SLUS00031", "t/3/T3.bin"));
	row(3, "sdmc:/t/3/T3.bin", NULL, "SLUS00031", STARTS, "T3", 0);
	CHECK(same_bytes(SAVES "/T3.id", rec_buf[0], strlen(rec_buf[0])) && !exists(SAVES "/T3.id.bak"));
	// 3b: record gone, a cut .bak: trunk would read it: refused before loading, the .bak kept
	disc("sdmc:/t/3b/TB.bin", 31);
	put_text(SAVES "/TB.id.bak", CUT);
	row(32, "sdmc:/t/3b/TB.bin", NULL, "SLUS00032", REFUSED_BEFORE, NULL, 0);
	CHECK(same_bytes(SAVES "/TB.id.bak", CUT, strlen(CUT)));
	// 4: base valid, the disc's size differs: trunk reads the names by size; a cut one shows no size and is passed
	// over (ps1-owner-6 C): an own name is made, the cut file untouched
	disc("sdmc:/t/4/T4.bin", 41);
	put_text(SAVES "/T4.id", rec(0, 40, "SLUS00040", "SLUS00040", "t/x/T4.bin"));
	put_text(SAVES "/T4 [SLUS00049].id", CUT);
	{ char nm[PATH_LEN]; saveid_begin("sdmc:/t/4/T4.bin", NULL, nm, sizeof(nm)); CHECK(saveid_provisional); }   // another game's name: its settings wait
	row(4, "sdmc:/t/4/T4.bin", NULL, "SLUS00041", STARTS, "T4 [SLUS00041]", 0);
	CHECK(same_bytes(SAVES "/T4 [SLUS00049].id", CUT, strlen(CUT)));
	// 4b: the same with a cut name that does show the disc's size (cut after its size line): trunk takes it as the
	// name before loading and after loading as this game's (its first serial matches): refused after loading
	disc("sdmc:/t/4b/T4B.bin", 41);
	put_text(SAVES "/T4B.id", rec(0, 40, "SLUS00040", "SLUS00040", "t/x/T4B.bin"));
	put_text(SAVES "/T4B [SLUS00041].id", "# BreadBox: the game these saves belong to\nversion=1\nsize=41\nfirst=SLUS00041\n");
	{ char nm[PATH_LEN]; saveid_begin("sdmc:/t/4b/T4B.bin", NULL, nm, sizeof(nm)); CHECK(saveid_provisional); }   // an unknown owner's settings wait
	row(42, "sdmc:/t/4b/T4B.bin", NULL, "SLUS00041", REFUSED_AFTER, NULL, 0);
	// 5: the same with a healthy name of the disc's size: that name, as trunk
	disc("sdmc:/t/5/T5.bin", 51);
	put_text(SAVES "/T5.id", rec(0, 50, "SLUS00050", "SLUS00050", "t/x/T5.bin"));
	put_text(SAVES "/T5 [SLUS00051].id", rec(1, 51, "SLUS00051", "SLUS00051", "t/5/T5.bin"));
	row(5, "sdmc:/t/5/T5.bin", NULL, "SLUS00051", STARTS, "T5 [SLUS00051]", 0);
	// 6: base another game's, the first own name cut: trunk would take it as free: refused after loading
	disc("sdmc:/t/6/T6.bin", 60);
	put_text(SAVES "/T6.id", rec(0, 60, "SLUS00061", "SLUS00061", "t/x/T6.bin"));
	put_text(SAVES "/T6 [SLUS00062].id", CUT);
	row(6, "sdmc:/t/6/T6.bin", NULL, "SLUS00062", REFUSED_AFTER, NULL, 0);
	CHECK(same_bytes(SAVES "/T6 [SLUS00062].id", CUT, strlen(CUT)));
	// 6b: the first own name cannot be read (an SD error: here a folder at its name): refused after loading
	disc("sdmc:/t/6b/T6B.bin", 60);
	put_text(SAVES "/T6B.id", rec(0, 60, "SLUS00061", "SLUS00061", "t/x/T6B.bin"));
	mkdir(SAVES "/T6B [SLUS00062].id", 0700);
	row(62, "sdmc:/t/6b/T6B.bin", NULL, "SLUS00062", REFUSED_AFTER, NULL, 0);
	rmdir(SAVES "/T6B [SLUS00062].id");
	// 7: base another game's, own names free: an own name is made (trunk)
	disc("sdmc:/t/7/T7.bin", 70);
	put_text(SAVES "/T7.id", rec(0, 70, "SLUS00071", "SLUS00071", "t/x/T7.bin"));
	row(7, "sdmc:/t/7/T7.bin", NULL, "SLUS00072", STARTS, "T7 [SLUS00072]", 0);
	// 8: base the same game (serial; a re-rip of another size), an unrelated cut name: a healthy deciding record
	// starts the game whatever else is damaged (ps1-owner-6 C)
	disc("sdmc:/t/8/T8.bin", 85);
	put_text(SAVES "/T8.id", rec(0, 80, "SLUS00081", "SLUS00081", "t/8/T8.bin"));
	put_text(SAVES "/T8 [SLUS00089].id", CUT);
	row(8, "sdmc:/t/8/T8.bin", NULL, "SLUS00081", STARTS, "T8", 0);
	// 9: the saves folder cannot be listed where trunk lists it (by size before loading): refused before loading
	disc("sdmc:/t/9/T9.bin", 91);
	put_text(SAVES "/T9.id", rec(0, 90, "SLUS00090", "SLUS00090", "t/x/T9.bin"));
	fail_opendir = true;
	CHECK(!saveid_preflight("sdmc:/t/9/T9.bin", NULL));
	fail_opendir = false;
	// 10: a .tmp beside the record is never read (trunk): the record decides
	disc("sdmc:/t/10/TA.bin", 100);
	put_text(SAVES "/TA.id", rec(0, 100, "SLUS00101", "SLUS00101", "t/10/TA.bin"));
	put_text(SAVES "/TA.id.tmp", CUT);
	row(10, "sdmc:/t/10/TA.bin", NULL, "SLUS00101", STARTS, "TA", 0);
}

/* B2 ownership stage, first items (B1B-OWNER-TABLE.md): trunk 1b975a54 behaves this way too. Each sequence below is
 * the reviewer's and is EXPECTED TO FAIL its rule until B2: the test passes while the trunk behaviour is still there,
 * and fails (asks to move the case into the table) once it is fixed. */
static int b2_open;
static void b2_expect(const char *rule, bool still_trunk)
{
	if (still_trunk) {
		b2_open++;
		printf("  B2 expected-fail: %s\n", rule);
	} else {
		failures++;
		printf("  B2 case now holds, move it into the decision table: %s\n", rule);
	}
	checks++;
}
static void b2_expected(void)
{
	ctx = "B2";
	reset();
	disc("sdmc:/b2/one/Twin.bin", 90);
	disc("sdmc:/b2/two/Twin.bin", 120);
	lib_add("Twin", 1, "sdmc:/b2/one/Twin.bin");
	lib_add("Twin", 1, "sdmc:/b2/two/Twin.bin");
	// a twin's card is opened before ownership is settled (the card rule reads its directory)
	card_of("Twin", "SLUS-00092");
	srm_opens = 0;
	launch_t l = launch("sdmc:/b2/one/Twin.bin", "Twin", "SLUS00091");
	b2_expect("a twin's memory card is read to decide whose it is", srm_opens > 0);
	// a mixed card (this serial and another's): the base name is claimed with the other game's saves on it
	reset();
	disc("sdmc:/b2/one/Twin.bin", 90); disc("sdmc:/b2/two/Twin.bin", 120);
	lib_add("Twin", 1, "sdmc:/b2/one/Twin.bin"); lib_add("Twin", 1, "sdmc:/b2/two/Twin.bin");
	{ const char *codes[] = { "SLUS-00091", "SLUS-00092" }; card_with(codes, 2, 1); put(SAVES "/Twin.srm", cardbuf, sizeof(cardbuf)); }
	l = launch("sdmc:/b2/one/Twin.bin", "Twin", "SLUS00091");
	b2_expect("a card holding this game's and another's saves goes to this game", !strcmp(l.name, "Twin"));
	// an unrelated readable name counts as the twin's own name
	reset();
	disc("sdmc:/b2/one/Twin.bin", 90); disc("sdmc:/b2/two/Twin.bin", 120);
	lib_add("Twin", 1, "sdmc:/b2/one/Twin.bin"); lib_add("Twin", 1, "sdmc:/b2/two/Twin.bin");
	card_of("Twin", "SLUS-00092");
	put_text(SAVES "/Twin [SLUS00093].id", rec(0, 100, "SLUS00093", "SLUS00093", "unrelated"));
	l = launch("sdmc:/b2/one/Twin.bin", "Twin", "SLUS00091");
	b2_expect("an unrelated game's name counts for the twin: the other twin's card is claimed", !strcmp(l.name, "Twin"));
	// no base record, no twin: an orphaned card of another game at the base name is claimed
	reset();
	disc("sdmc:/b2/o/Orphan.bin", 50);
	card_of("Orphan", "SLUS-00052");
	l = launch("sdmc:/b2/o/Orphan.bin", NULL, "SLUS00051");
	b2_expect("an orphaned card of another game at the base name is claimed", !strcmp(l.name, "Orphan"));
	// the first same-sized alias wins before its serial is looked at
	reset();
	disc("sdmc:/b2/s/Size.bin", 61);
	put_text(SAVES "/Size.id", rec(0, 60, "SLUS00060", "SLUS00060", "x"));
	put_text(SAVES "/Size [AAAA00001].id", rec(1, 61, NULL, NULL, "y"));   // another game of the same size, no serial
	l = launch("sdmc:/b2/s/Size.bin", NULL, "SLUS00061");
	b2_expect("a same-sized record without serials is taken as this game's", !strcmp(l.name, "Size [AAAA00001]"));
	// fixes made in round 4 and taken back to trunk's selection (ps1-owner-5): B2 items
	reset();
	disc("sdmc:/b2/m/Many.bin", 90);
	put_text(SAVES "/Many.id", rec(0, 80, "SLUS00090", "SLUS00090", "x"));
	put_text(SAVES "/Many [SLUS00091]-2.id", rec(1, 91, "SLUS00091", "SLUS00091", "old"));
	l = launch("sdmc:/b2/m/Many.bin", NULL, "SLUS00091");
	b2_expect("a healthy own \"-2\" is not looked for while the first own name is free", !strcmp(l.name, "Many [SLUS00091]") && l.created);
	put_text(SAVES "/Many [SLUS00091].id", CUT);
	l = launch("sdmc:/b2/m/Many.bin", NULL, "SLUS00091");
	b2_expect("a cut first own name refuses though a healthy \"-2\" exists", saveid_unreadable);
	reset();
	disc("sdmc:/b2/f/Full.bin", 90);
	put_text(SAVES "/Full.id", rec(0, 80, "SLUS00090", "SLUS00090", "x"));
	for (int k = 1; k <= ID_ALIASES; k++) {
		char q[PATH_LEN];
		if (k == 1) snprintf(q, sizeof(q), SAVES "/Full [SLUS00091].id");
		else snprintf(q, sizeof(q), SAVES "/Full [SLUS00091]-%d.id", k);
		put_text(q, rec(0, 80, "SLUS00090", "SLUS00090", "x"));
	}
	l = launch("sdmc:/b2/f/Full.bin", NULL, "SLUS00091");
	{
		char fb[PATH_LEN];
		snprintf(fb, sizeof(fb), SAVES "/%s.id", l.name);
		put_text(fb, rec(2, 91, "SLUS00092", "SLUS00092", "y"));
		l = launch("sdmc:/b2/f/Full.bin", NULL, "SLUS00091");
		rec_t r; rec_read(l.name, &r);
		b2_expect("with every own name taken, the disc-place name is used even when another game's record is there",
			!saveid_unreadable && rec_has(&r, "SLUS00091"));
	}
	lib_clear();
	printf("B2: %d expected-fail sequences (trunk behaviour, B1B-OWNER-TABLE.md)\n", b2_open);
}

// the record file: damaged, unwritable, odd sizes
static void records(void)
{
	ctx = "records";
	reset();
	disc("sdmc:/r/Junk.bin", 10);
	put_text(SAVES "/Junk.id", "garbage\nsize=\n");   // no writer made it: unreadable, kept, the start refused
	CHECK(!strcmp(launch("sdmc:/r/Junk.bin", NULL, "SLUS00001").name, "Junk [?]") && saveid_unreadable);
	CHECK(file_size(SAVES "/Junk.id") == 14);
	rec_t r;

	// a replace interrupted after the old record moved away: recovered
	disc("sdmc:/r/Cut.bin", 20);
	CHECK(!strcmp(launch("sdmc:/r/Cut.bin", NULL, "SLUS00002").name, "Cut"));
	if (rename(SAVES "/Cut.id", SAVES "/Cut.id.bak"))
		exit(2);
	disc("sdmc:/r/other/Cut.bin", 21);
	CHECK(!strcmp(launch("sdmc:/r/other/Cut.bin", NULL, "SLUS00003").name, "Cut [SLUS00003]"));

	// cannot write the record: the game still starts, nothing else is touched
	disc("sdmc:/r/Ro.bin", 30);
	chmod(SAVES, 0555);
	if (access(SAVES, W_OK) != 0) {
		launch_t l = launch("sdmc:/r/Ro.bin", NULL, "SLUS00004");
		CHECK(!strcmp(l.name, "Ro") && !exists(SAVES "/Ro.id"));
	}
	chmod(SAVES, 0777);

	// a missing disc file (size unknown) is not told apart: as before
	launch_t m = launch("sdmc:/r/missing.bin", NULL, "");
	CHECK(!strcmp(m.name, "missing"));
	disc("sdmc:/r/x/missing.bin", 40);
	CHECK(!strcmp(launch("sdmc:/r/x/missing.bin", NULL, "").name, "missing"));
	id_of("missing", &r);
	CHECK(r.size == 40);

	// a name already taken by yet another game: the next one
	disc("sdmc:/r/Taken.bin", 50);
	disc("sdmc:/r/t2/Taken.bin", 51);
	CHECK(!strcmp(launch("sdmc:/r/Taken.bin", NULL, "SLUS00005").name, "Taken"));
	put_text(SAVES "/Taken [SLUS00006].id", "# BreadBox: the game these saves belong to\nversion=1\nsize=999\nfirst=SLUS00007\nserial=SLUS00007\ndisc=r/x/taken.bin\n");
	launch_t t = launch("sdmc:/r/t2/Taken.bin", NULL, "SLUS00006");
	CHECK(!strcmp(t.name, "Taken [SLUS00006]-2") && t.created);
	CHECK(!strcmp(launch("sdmc:/r/t2/Taken.bin", NULL, "SLUS00006").name, "Taken [SLUS00006]-2"));

	// every numbered name taken: one named after the disc's place, recorded
	disc("sdmc:/r/full/Full.bin", 60);
	disc("sdmc:/r/Full.bin", 61);
	CHECK(!strcmp(launch("sdmc:/r/Full.bin", NULL, "SLUS00008").name, "Full"));
	for (int k = 1; k <= ID_ALIASES; k++) {
		char p[PATH_LEN];
		if (k == 1) snprintf(p, sizeof(p), SAVES "/Full [SLUS00009].id");
		else snprintf(p, sizeof(p), SAVES "/Full [SLUS00009]-%d.id", k);
		put_text(p, "# BreadBox: the game these saves belong to\nversion=1\nsize=999\nfirst=SLUS00010\nserial=SLUS00010\ndisc=r/x/full.bin\n");
	}
	launch_t full = launch("sdmc:/r/full/Full.bin", NULL, "SLUS00009");
	CHECK(!strncmp(full.name, "Full [SLUS00009-", 16) && full.created);
	CHECK(!strcmp(launch("sdmc:/r/full/Full.bin", NULL, "SLUS00009").name, full.name));
	char fid[PATH_LEN];
	snprintf(fid, sizeof(fid), SAVES "/%s.id", full.name);
	CHECK(exists(fid));

	// many games with one name and one serial-less size each
	for (int i = 0; i < 20; i++) {
		char p[64];
		snprintf(p, sizeof(p), "sdmc:/many/%d/m.bin", i);
		disc(p, 100 + i);
		launch_t l = launch(p, NULL, "");
		CHECK(i ? strncmp(l.name, "m [", 3) == 0 : !strcmp(l.name, "m"));
		CHECK(!strcmp(launch(p, NULL, "").begun, l.name));
	}
	CHECK(file_size(SAVES "/m.id") > 0);
}

// serial spellings and the memory card reader
static void serials(void)
{
	ctx = "serials";
	char s[10];
	serial_norm("SLUS00594", s); CHECK(!strcmp(s, "SLUS00594"));
	serial_norm("slus-005.94", s); CHECK(!strcmp(s, "SLUS00594"));
	serial_norm("SLUS99999", s); CHECK(!s[0]);
	serial_norm("MAINEXE", s); CHECK(!s[0]);
	serial_norm("SLUS005941", s); CHECK(!s[0]);
	serial_norm("", s); CHECK(!s[0]);
	serial_norm(NULL, s); CHECK(!s[0]);
	reset();
	snprintf(cur.base, sizeof(cur.base), "c");
	const char *codes[] = { "SCUS-94163", "SLUS-00594" };
	card_with(codes, 2, 1);
	put(SAVES "/c.srm", cardbuf, sizeof(cardbuf));
	CHECK(!card_of_others("SLUS00594"));
	CHECK(!card_of_others("SCUS94163"));
	CHECK(card_of_others("SLUS00001"));
	cardbuf[128 * 2] = 0x52;   // a middle block only: not a save's first block
	put(SAVES "/c.srm", cardbuf, sizeof(cardbuf));
	CHECK(card_of_others("SLUS00594"));
	cardbuf[128] = 0xA1;       // deleted
	put(SAVES "/c.srm", cardbuf, sizeof(cardbuf));
	CHECK(!card_of_others("SLUS00001"));
}

// Invalid identities must fail closed
static void fail_closed(void)
{
	ctx = "fail closed";
	reset();
	disc("sdmc:/x/1/game.bin", 1000);
	disc("sdmc:/x/2/game.bin", 2000);
	launch_t a = launch("sdmc:/x/1/game.bin", NULL, "SLUS00001");
	CHECK(!strcmp(a.name, "game") && !saveid_provisional && !saveid_unrecorded);
	// another game with that name, its size known before loading: none of the
	// owner's per-game settings may apply while it loads
	char begun[PATH_LEN];
	saveid_begin("sdmc:/x/2/game.bin", NULL, begun, sizeof(begun));
	CHECK(!strcmp(begun, "game") && saveid_provisional);
	bool created;
	CHECK(saveid_confirm("SLUS00002", begun, sizeof(begun), &created) && strcmp(begun, "game") && created);
	saveid_begin("sdmc:/x/1/game.bin", NULL, begun, sizeof(begun));
	CHECK(!saveid_provisional);   // the owner itself
	// a disc whose size can't be read is no longer "the same game": its
	// serial decides when the record has serials (a record without a disc 1
	// serial: first started from disc 2)
	reset();
	put_text(SAVES "/game.id", "# BreadBox: the game these saves belong to\nversion=1\nsize=1000\nserial=SLUS00001\ndisc=x/1/game.bin\n");
	launch_t m = launch("sdmc:/x/9/game.bin", NULL, "SLUS00003");
	CHECK(strcmp(m.name, "game") && m.created);
	launch_t o = launch("sdmc:/x/9/game.bin", NULL, "SLUS00001");
	CHECK(!strcmp(o.name, "game"));   // the owner's serial: the owner's saves
	// the owner record can't be written: said so (the next twin couldn't tell)
	reset();
	disc("sdmc:/x/1/game.bin", 1000);
	chmod(SAVES, 0555);
	launch_t r = launch("sdmc:/x/1/game.bin", NULL, "SLUS00001");
	CHECK(!strcmp(r.name, "game") && saveid_unrecorded);
	chmod(SAVES, 0755);
	r = launch("sdmc:/x/1/game.bin", NULL, "SLUS00001");
	CHECK(!saveid_unrecorded && exists(SAVES "/game.id"));
}

int main(void)
{
	char dir[4096];
	if (!test_mkdtemp(dir, sizeof(dir), "saveid") || chdir(dir))
		return 2;
	reviewer();
	generic_names();
	legacy();
	renamed();
	moved();
	multi_disc();
	records();
	short_reads();
	oversize_record();
	legacy_twins();
	decision_table();
	b2_expected();
	serials();
	fail_closed();
	lib_clear();
	if (chdir("/"))
		return 2;
	if (test_rmtree(dir)) {}
	printf("saveid: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
