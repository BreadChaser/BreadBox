/* The BIOS catalogue: files known by content, remembered between launches, and what each choice resolves to.
 * Every BIOS here is a dummy with made-up contents: no real BIOS is in the repository. */
#define TEST_TMPDIR_RMTREE
#include <dirent.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include <time.h>
#include <zlib.h>
#include "test_tmpdir.h"
#include "bb_bios.h"
static bool track_scan, closing;
static bb_setting_list *waiting;
static unsigned stop_at;
static unsigned entries_seen, tick_ms, tick_step;
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir)
{
	if (track_scan) entries_seen++;
	if (waiting && bb_bios_card_reads() >= stop_at) {
		assert(bb_settings_read_stop(waiting, !closing, !closing) == closing);
		waiting = NULL;
	}
	return __real_readdir(dir);
}
int __real_clock_gettime(clockid_t, struct timespec *);
int __wrap_clock_gettime(clockid_t clock, struct timespec *now)
{
	if (!track_scan) return __real_clock_gettime(clock, now);
	tick_ms += tick_step;
	*now = (struct timespec){.tv_sec = tick_ms / 1000, .tv_nsec = (long)(tick_ms % 1000) * 1000000};
	return 0;
}
#include "bb_paths.h"

static char dir[900], index_file[900];

/* A PlayStation-looking image: the header bytes the core checks, a version text, the region mark, filler from seed. */
static void ps1_file(const char *name, const char *version, const char *region_mark, unsigned seed)
{
	static unsigned char img[524288];
	for (size_t i = 0; i < sizeof(img); i++) img[i] = (unsigned char)((i * 31u + seed) >> 3);
	memcpy(img + 1, "\x00\x08\x3c\x3f", 4);
	snprintf((char *)img + 0x108, 64, "System ROM Version %s 12/04/95 A", version);
	memcpy(img + 0x7ff51, region_mark, 2);
	char path[1900];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(img, 1, sizeof(img), f) == sizeof(img));
	fclose(f);
}
static void gba_file(const char *name, unsigned char first, unsigned seed)
{
	unsigned char img[16384];
	for (size_t i = 0; i < sizeof(img); i++) img[i] = (unsigned char)(i + seed);
	img[0] = first;
	char path[1900];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(img, 1, sizeof(img), f) == sizeof(img));
	fclose(f);
}
static void junk_file(const char *name, size_t size)
{
	char path[1900];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "wb");
	for (size_t i = 0; i < size; i++) fputc('x', f);
	fclose(f);
}

typedef struct { bb_bios_entry e; uint32_t size, mtime; uint8_t kind, rank; } fixture_record;

static fixture_record index_entry(const char *name, unsigned kind, unsigned crc)
{
	char path[1900];
	struct stat st;
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	assert(!stat(path, &st));
	fixture_record row;
	memset(&row, 0, sizeof(row));
	strcpy(row.e.file, name);
	strcpy(row.e.name, "Bogus");
	row.e.crc = crc;
	row.size = st.st_size;
	row.mtime = st.st_mtime;
	row.kind = kind;
	return row;
}

static unsigned refresh(bb_bios_system system)
{
	bb_bios_refresh();
	return bb_bios_count(system);
}

int main(void)
{
	char saved_dir[600], folder[900];
	assert(!strcmp(bb_bios_folder(), BBP_BIOS_DIR));
	assert(test_mkdtemp(saved_dir, sizeof(saved_dir), "bios"));
	snprintf(index_file, sizeof(index_file), "%s/index.bin", saved_dir);
	snprintf(folder, sizeof(folder), "%s/bios", saved_dir);
	assert(!mkdir(folder, 0777));
	snprintf(dir, sizeof(dir), "%s", folder);
	bb_bios_set_paths(folder, index_file);
	assert(!strcmp(bb_bios_folder(), folder));

	/* nothing there: no files, only the two built-in choices */
	assert(refresh(BB_BIOS_PS1) == 0 && refresh(BB_BIOS_GBA) == 0);
	const bb_bios_entry *p = bb_bios_resolve(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, BB_BIOS_REGION_US);
	assert(!p);
	assert(bb_bios_step(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, 1) == BB_BIOS_BUILTIN);
	assert(bb_bios_step(BB_BIOS_PS1, BB_BIOS_BUILTIN, 1) == BB_BIOS_AUTOMATIC);
	bb_bios_forget();

	/* Stop from the UI between two actual reads. A close also abandons the card. */
	const char *paths[] = {"T-10.bin", "t-2.bin", "Alpha.bin", "ps1/Alpha.bin",
		"Silent Hill (Japan) [T-Chinese v2.0].bin", "Silent Hill (Japan) [T-Chinese v1.0].bin"};
	char subdir[1024];
	snprintf(subdir,sizeof(subdir),"%s/ps1",dir);
	assert(!mkdir(subdir,0777));
	for (unsigned i=0;i<6;i++) ps1_file(paths[i],"2.2"," J",100+i);
	for (int mode=0;mode<2;mode++) {
		bb_setting_list partial={0};
		bb_bios_forget();
		closing=mode!=0;
		waiting=&partial;
		stop_at=bb_bios_card_reads()+2;
		bb_bios_choices(BB_BIOS_PS1,0,&partial);
		assert(!waiting && partial.stop && partial.count==4 && !strcmp(partial.notice,"Search incomplete"));
		assert(bb_bios_card_reads()==stop_at);
		free(partial.items);
	}
	bb_setting_list sorted={0};
	bb_bios_choices(BB_BIOS_PS1,0,&sorted);
	assert(sorted.count==8 && !sorted.notice);
	assert(!strcmp(sorted.items[2].label,paths[2]) && !strcmp(sorted.items[3].label,paths[3]));
	assert(!strcmp(sorted.items[4].label,paths[5]) && !strcmp(sorted.items[5].label,paths[4]));
	assert(!strcmp(bb_bios_row_label(BB_BIOS_PS1,sorted.items[5].value),paths[4]));
	assert(strstr(sorted.items[6].label,"t-2.bin") && strstr(sorted.items[7].label,"T-10.bin"));
	for (int i=0;i<sorted.count;i++) {
		assert(bb_bios_step(BB_BIOS_PS1,sorted.items[i].value,1)==sorted.items[(i+1)%sorted.count].value);
		assert(bb_bios_step(BB_BIOS_PS1,sorted.items[i].value,-1)==sorted.items[(i+sorted.count-1)%sorted.count].value);
	}
	free(sorted.items);
	for (unsigned i=0;i<6;i++) {
		char file[1100];
		snprintf(file,sizeof(file),"%s/%s",dir,paths[i]);
		assert(!unlink(file));
	}
	assert(!rmdir(subdir));
	bb_bios_forget();

	/* Real format markers do not make a short image or an excluded filename usable. */
	const struct { const char *name; off_t size; } rejected[] = {
		{"short.bin", 524287}, {"gba_bios.bin", 16383},
		{"HLE", 524288}, {"extra-UNiRom.bin", 524288},
	};
	gba_file("gba_bios.bin", 0x18, 9);
	ps1_file("short.bin", "2.2", "  ", 1);
	ps1_file("HLE", "2.2", "  ", 1);
	ps1_file("extra-UNiRom.bin", "2.2", "  ", 1);
	unsigned reads_before_rejected = bb_bios_card_reads();
	for (size_t i = 0; i < sizeof(rejected) / sizeof(*rejected); i++) {
		char rejected_path[1000];
		snprintf(rejected_path, sizeof(rejected_path), "%s/%s", dir, rejected[i].name);
		assert(!truncate(rejected_path, rejected[i].size));
	}
	assert(refresh(BB_BIOS_PS1) == 0 && bb_bios_count(BB_BIOS_GBA) == 0);
	assert(bb_bios_card_reads() == reads_before_rejected);
	for (size_t i = 0; i < sizeof(rejected) / sizeof(*rejected); i++) {
		char rejected_path[1000];
		snprintf(rejected_path, sizeof(rejected_path), "%s/%s", dir, rejected[i].name);
		assert(!unlink(rejected_path));
	}

	/* a European file under a name the core scans last, a US one, junk of the same size, a lookalike that is no BIOS,
	 * other 16 KiB files the GBA core never reads */
	ps1_file("zzz-europe.bin", "4.1", " E", 7);
	ps1_file("scph1001.bin", "2.2", "  ", 1);
	ps1_file("scph5501.bin", "3.0", "  ", 2);
	junk_file("notes.bin", 524288);
	junk_file("tiny.txt", 100);
	gba_file("other.bin", 0x18, 9);
	unsigned before = bb_bios_card_reads();
	assert(refresh(BB_BIOS_PS1) == 3);
	assert(bb_bios_card_reads() - before == 4);   /* three BIOS images and the junk file of that size, each read once */
	/* the core's order: its named files first (scph5501 before scph1001), then the rest */
	assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 0)->file, "scph5501.bin"));
	assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 1)->file, "scph1001.bin"));
	assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 2)->file, "zzz-europe.bin"));
	assert(bb_bios_at(BB_BIOS_PS1, 3) == NULL);
	assert(bb_bios_at(BB_BIOS_PS1, 2)->region == BB_BIOS_REGION_EU && bb_bios_at(BB_BIOS_PS1, 1)->region == BB_BIOS_REGION_US);
	/* names: no retail checksum (made-up contents), so the file's own name, then the image's own region and version */
	assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 0)->name, "scph5501.bin (USA, 3.0)"));
	assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 2)->name, "zzz-europe.bin (Europe, 4.1)"));
	assert(bb_bios_count(BB_BIOS_GBA) == 0);   /* other.bin is not the one file the GBA core reads */
	bb_bios_forget();

	/* remembered: a second look, from the index, opens no file; a new file is read alone */
	before = bb_bios_card_reads();
	assert(refresh(BB_BIOS_PS1) == 3);
	assert(bb_bios_card_reads() == before);
	assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 0)->name, "scph5501.bin (USA, 3.0)"));
	bb_bios_forget();
	ps1_file("scph7001.bin", "4.1", "  ", 4);
	assert(refresh(BB_BIOS_PS1) == 4 && bb_bios_card_reads() - before == 1);
	assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 0)->file, "scph5501.bin") && !strcmp(bb_bios_at(BB_BIOS_PS1, 1)->file, "scph7001.bin"));
	/* a changed file (same name, other contents and date) is read again; a removed one is gone */
	char path[1900];
	snprintf(path, sizeof(path), "%s/scph7001.bin", folder);
	ps1_file("scph7001.bin", "4.5", "  ", 5);
	struct utimbuf later = {1000000000, 1000000000};
	assert(!utime(path, &later));
	before = bb_bios_card_reads();
	assert(refresh(BB_BIOS_PS1) == 4 && bb_bios_card_reads() - before == 1);
	assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 1)->name, "scph7001.bin (USA, 4.5)"));
	assert(!unlink(path));
	assert(refresh(BB_BIOS_PS1) == 3);
	bb_bios_forget();

	/* a damaged index is ignored, not trusted */
	FILE *f = fopen(index_file, "wb");
	fputs("garbage\n", f);
	fclose(f);
	before = bb_bios_card_reads();
	assert(refresh(BB_BIOS_PS1) == 3 && bb_bios_card_reads() - before == 4);
	bb_bios_forget();

	/* choices: the stored value is the file's checksum, so adding or renaming files cannot move a game's choice */
	assert(refresh(BB_BIOS_PS1) == 3);
	int us30 = (int)bb_bios_at(BB_BIOS_PS1, 0)->crc, eu41 = (int)bb_bios_at(BB_BIOS_PS1, 2)->crc;
	assert(us30 != BB_BIOS_AUTOMATIC && us30 != BB_BIOS_BUILTIN && eu41 != BB_BIOS_AUTOMATIC && eu41 != BB_BIOS_BUILTIN && us30 != eu41);
	assert(!strcmp(bb_bios_label(BB_BIOS_PS1, BB_BIOS_AUTOMATIC), "Automatic"));
	assert(!strcmp(bb_bios_label(BB_BIOS_PS1, BB_BIOS_BUILTIN), "Built-in"));
	assert(!strcmp(bb_bios_label(BB_BIOS_PS1, us30), "scph5501.bin (USA, 3.0)"));
	assert(!strcmp(bb_bios_label(BB_BIOS_PS1, 12345), "Missing file"));
	int v = BB_BIOS_AUTOMATIC, seen[8], n = 0;
	do { seen[n++] = v; v = bb_bios_step(BB_BIOS_PS1, v, 1); } while (v != BB_BIOS_AUTOMATIC && n < 8);
	assert(n == 5 && seen[1] == BB_BIOS_BUILTIN && seen[2] == (int)bb_bios_at(BB_BIOS_PS1, 1)->crc && seen[3] == us30);   /* Automatic, Built-in, then each file */
	assert(bb_bios_step(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, -1) == eu41);   /* and back the other way */
	assert(bb_bios_step(BB_BIOS_PS1, 12345, -1) == eu41);
	assert(bb_bios_step(BB_BIOS_PS1, 12345, 1) == BB_BIOS_BUILTIN);
	assert(bb_bios_step(BB_BIOS_PS1, us30, -1) == seen[2]);
	/* text form in the option files */
	char text[9];
	int back = -1;
	assert(!strcmp(bb_bios_to_text(BB_BIOS_AUTOMATIC, text), "auto") && bb_bios_from_text("auto", &back) && back == BB_BIOS_AUTOMATIC);
	assert(!strcmp(bb_bios_to_text(BB_BIOS_BUILTIN, text), "HLE") && bb_bios_from_text("HLE", &back) && back == BB_BIOS_BUILTIN);
	bb_bios_to_text(us30, text);
	assert(strlen(text) == 8 && bb_bios_from_text(text, &back) && back == us30);
	assert(!bb_bios_from_text("abcd0123z", &back) && !bb_bios_from_text("zzzzzzzz", &back) && !bb_bios_from_text("1234", &back) && !bb_bios_from_text("00000001", &back) && !bb_bios_from_text(NULL, &back));

	/* Automatic is what the core did: the disc's region first, then US, then any region, then built-in */
	p = bb_bios_resolve(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, BB_BIOS_REGION_EU);
	assert(p && !strcmp(p->file, "zzz-europe.bin"));
	p = bb_bios_resolve(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, BB_BIOS_REGION_US);
	assert(p && !strcmp(p->file, "scph5501.bin"));   /* first US file in the core's name order */
	p = bb_bios_resolve(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, BB_BIOS_REGION_JP);
	assert(p && !strcmp(p->file, "scph5501.bin"));   /* no Japanese file: US is tried first, as psxMemReset does */
	/* explicit choices */
	p = bb_bios_resolve(BB_BIOS_PS1, eu41, BB_BIOS_REGION_US);
	assert(p && p->crc == (uint32_t)eu41 && !strcmp(p->file, "zzz-europe.bin"));   /* the player's file, whatever the disc's region */
	p = bb_bios_resolve(BB_BIOS_PS1, BB_BIOS_BUILTIN, BB_BIOS_REGION_EU);
	assert(!p);
	p = bb_bios_resolve(BB_BIOS_PS1, 424242, BB_BIOS_REGION_US);   /* the file is gone: Automatic, and it says so */
	assert(p && p->crc != 424242 && !strcmp(p->file, "scph5501.bin"));
	bb_bios_forget();

	/* Per-system folders: bios/ps1 and bios/gba hold their own system's files under any name, beside the flat folder. */
	{
		char sub[1000];
		snprintf(sub, sizeof(sub), "%s/ps1", folder);
		assert(!mkdir(sub, 0777));
		snprintf(sub, sizeof(sub), "%s/gba", folder);
		assert(!mkdir(sub, 0777));
		ps1_file("ps1/SilentHill.bin", "3.0", " J", 21);       /* a modified BIOS: no retail checksum */
		ps1_file("ps1/scph5501.bin", "3.0", "  ", 2);          /* the very file that is also in the flat folder */
		ps1_file("ps1/Silent Hill.bin", "3.0", "  ", 25);    /* names with a space, in the folder and beside it */
		ps1_file("Silent Hill.bin", "3.0", "  ", 26);
		ps1_file("ps1/UniRom-9.bin", "3.0", "  ", 23);         /* never a BIOS, wherever it is */
		junk_file("ps1/save-card.bin", 524288);                 /* the size of a BIOS, not one */
		ps1_file("gba/misplaced.bin", "3.0", "  ", 24);        /* a PlayStation image in the GBA folder is nothing */
		gba_file("ps1/gba_bios.bin", 0x18, 5);                  /* and a GBA image in the PlayStation folder */
		gba_file("gba/custom.bin", 0x18, 5);
		gba_file("gba/not-a-bios.bin", 0x20, 6);                /* the core only takes an image starting with its branch */
		junk_file("gba/too-big.bin", 16385);
		unsigned before_sub = bb_bios_card_reads();
		assert(refresh(BB_BIOS_PS1) == 6 && bb_bios_count(BB_BIOS_GBA) == 1);
		/* read once each: the modified BIOS, the copy, the junk of BIOS size, and the two 16 KiB files of the right size;
		 * UniRom and the files of a size the folder's system never takes stay closed */
		assert(bb_bios_card_reads() - before_sub == 7);
		const bb_bios_entry *custom = NULL;
		for (unsigned i = 0; i < bb_bios_count(BB_BIOS_PS1); i++)
			if (!strcmp(bb_bios_at(BB_BIOS_PS1, i)->file, "ps1/SilentHill.bin")) custom = bb_bios_at(BB_BIOS_PS1, i);
		assert(custom && !strcmp(custom->name, "SilentHill.bin (Japan, 3.0)") && custom->region == BB_BIOS_REGION_JP);
		/* the same BIOS in the flat folder and in ps1/ is one choice, the flat file (same rank, listed first) */
		assert(!strcmp(bb_bios_at(BB_BIOS_PS1, 0)->file, "scph5501.bin"));
		for (unsigned i = 0; i < bb_bios_count(BB_BIOS_PS1); i++) {
			assert(strcmp(bb_bios_at(BB_BIOS_PS1, i)->file, "ps1/scph5501.bin"));
			assert(!strstr(bb_bios_at(BB_BIOS_PS1, i)->file, "..") && strcmp(bb_bios_at(BB_BIOS_PS1, i)->file, "ps1/UniRom-9.bin"));
		}
		assert(!strcmp(bb_bios_at(BB_BIOS_GBA, 0)->file, "gba/custom.bin") && !strcmp(bb_bios_at(BB_BIOS_GBA, 0)->name, "gba/custom.bin"));
		/* a space in a name is part of it: listed, labelled, remembered and found again by path */
		unsigned spaced = 0;
		for (unsigned i = 0; i < bb_bios_count(BB_BIOS_PS1); i++) {
			const bb_bios_entry *e = bb_bios_at(BB_BIOS_PS1, i);
			if (!strcmp(e->file, "ps1/Silent Hill.bin") || !strcmp(e->file, "Silent Hill.bin")) {
				assert(!strcmp(e->name, "Silent Hill.bin (USA, 3.0)"));
				spaced++;
				const bb_bios_entry *r = bb_bios_resolve(BB_BIOS_PS1, (int)e->crc, BB_BIOS_REGION_US);
				assert(r && !strcmp(r->file, e->file) && !strcmp(bb_bios_label(BB_BIOS_PS1, (int)e->crc), e->name));
			}
		}
		assert(spaced == 2);
		/* the choice is the checksum; it resolves to the file in its folder, whatever the disc's region */
		const uint32_t custom_crc = custom->crc;
		p = bb_bios_resolve(BB_BIOS_PS1, (int)custom_crc, BB_BIOS_REGION_EU);
		assert(p && p->crc == custom_crc && !strcmp(p->file, "ps1/SilentHill.bin"));
		assert(!strcmp(bb_bios_label(BB_BIOS_PS1, (int)custom_crc), "SilentHill.bin (Japan, 3.0)"));
		/* remembered, with the folder in the path: a second look opens no file */
		bb_bios_forget();
		before_sub = bb_bios_card_reads();
		assert(refresh(BB_BIOS_PS1) == 6 && bb_bios_count(BB_BIOS_GBA) == 1 && bb_bios_card_reads() == before_sub);
		assert(!strcmp(bb_bios_label(BB_BIOS_PS1, (int)custom_crc), "SilentHill.bin (Japan, 3.0)"));
		spaced = 0;
		for (unsigned i = 0; i < bb_bios_count(BB_BIOS_PS1); i++)   /* the same, read back from the cache file */
			spaced += !strcmp(bb_bios_at(BB_BIOS_PS1, i)->name, "Silent Hill.bin (USA, 3.0)") &&
			          (!strcmp(bb_bios_at(BB_BIOS_PS1, i)->file, "ps1/Silent Hill.bin") || !strcmp(bb_bios_at(BB_BIOS_PS1, i)->file, "Silent Hill.bin"));
		assert(spaced == 2);
		/* a file moved out of its folder is one new file and one gone, never two */
		snprintf(sub, sizeof(sub), "%s/ps1/SilentHill.bin", folder);
		char moved[1000];
		snprintf(moved, sizeof(moved), "%s/SilentHill.bin", folder);
		assert(!rename(sub, moved));
		assert(refresh(BB_BIOS_PS1) == 6 && !strcmp(bb_bios_resolve(BB_BIOS_PS1, (int)custom_crc, 0)->file, "SilentHill.bin"));
		assert(!strcmp(bb_bios_label(BB_BIOS_PS1, (int)custom_crc), "SilentHill.bin (Japan, 3.0)"));
		/* a copy in both: still one choice */
		ps1_file("ps1/SilentHill.bin", "3.0", " J", 21);
		assert(refresh(BB_BIOS_PS1) == 6);
		bb_bios_forget();

		/* a damaged cache row naming a path outside the BIOS folder, or a folder of the other system, is read again */
		const struct { const char *file; unsigned kind; } bad[] = {
			{"ps1/../scph5501.bin", BB_BIOS_PS1 + 1}, {"../ps1/x.bin", BB_BIOS_PS1 + 1}, {"ps1/ps1/x.bin", BB_BIOS_PS1 + 1},
			{"gba/custom.bin", BB_BIOS_PS1 + 1}, {"ps1/", BB_BIOS_PS1 + 1}, {"ps1/.", BB_BIOS_PS1 + 1}, {"ps1/..", BB_BIOS_PS1 + 1},
		};
		fixture_record rows2[sizeof(bad) / sizeof(*bad)];
		for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
			memset(&rows2[i], 0, sizeof(rows2[i]));
			strcpy(rows2[i].e.file, bad[i].file);
			strcpy(rows2[i].e.name, "Planted");
			rows2[i].e.crc = 0x12345678u + i;
			rows2[i].size = 524288;
			rows2[i].kind = bad[i].kind;
		}
		const uint32_t header2[] = {0x35465742, sizeof(bad) / sizeof(*bad), crc32(0, (const Bytef *)rows2, sizeof(rows2))};
		f = fopen(index_file, "wb");
		assert(f && fwrite(header2, sizeof(header2), 1, f) == 1 && fwrite(rows2, sizeof(rows2), 1, f) == 1 && !fclose(f));
		assert(refresh(BB_BIOS_PS1) == 6 && bb_bios_count(BB_BIOS_GBA) == 1);
		for (unsigned i = 0; i < bb_bios_count(BB_BIOS_PS1); i++)
			assert(strcmp(bb_bios_at(BB_BIOS_PS1, i)->name, "Planted") && !strstr(bb_bios_at(BB_BIOS_PS1, i)->file, ".."));
		bb_bios_forget();

		/* the older cache (before paths and file names in labels) is not trusted */
		f = fopen(index_file, "wb");
		const uint32_t old_header[] = {0x34465742, 0, 0};
		assert(f && fwrite(old_header, sizeof(old_header), 1, f) == 1 && !fclose(f));
		before_sub = bb_bios_card_reads();
		assert(refresh(BB_BIOS_PS1) == 6 && bb_bios_card_reads() > before_sub);
		bb_bios_forget();

		/* clean up: the later checks start from the flat folder alone */
		const char *gone[] = {"ps1/SilentHill.bin", "ps1/Silent Hill.bin", "Silent Hill.bin", "ps1/scph5501.bin", "ps1/UniRom-9.bin", "ps1/save-card.bin", "gba/misplaced.bin",
		                      "ps1/gba_bios.bin", "gba/custom.bin", "gba/not-a-bios.bin", "gba/too-big.bin", "SilentHill.bin"};
		for (unsigned i = 0; i < sizeof(gone) / sizeof(*gone); i++) {
			snprintf(sub, sizeof(sub), "%s/%s", folder, gone[i]);
			assert(!unlink(sub));
		}
		snprintf(sub, sizeof(sub), "%s/ps1", folder);
		assert(!rmdir(sub));
		snprintf(sub, sizeof(sub), "%s/gba", folder);
		assert(!rmdir(sub));
		assert(!unlink(index_file));
		assert(refresh(BB_BIOS_PS1) == 3 && bb_bios_count(BB_BIOS_GBA) == 0);
		bb_bios_forget();
	}

	/* GBA: the one file the core reads, if it starts like a BIOS */
	gba_file("gba_bios.bin", 0x20, 3);
	assert(refresh(BB_BIOS_GBA) == 0);   /* first byte is not an ARM branch the core accepts */
	gba_file("gba_bios.bin", 0x18, 3);
	snprintf(path, sizeof(path), "%s/gba_bios.bin", folder);
	struct utimbuf newer = {1100000000, 1100000000};   /* a changed file differs in its date (the card keeps whole seconds) */
	assert(!utime(path, &newer));
	assert(refresh(BB_BIOS_GBA) == 1);
	assert(!strcmp(bb_bios_at(BB_BIOS_GBA, 0)->name, "Other GBA BIOS"));   /* made-up contents: not the retail checksum */
	assert(bb_bios_count(BB_BIOS_PS1) == 3);   /* the systems do not mix */
	p = bb_bios_resolve(BB_BIOS_GBA, BB_BIOS_AUTOMATIC, 0);
	assert(p);
	p = bb_bios_resolve(BB_BIOS_GBA, BB_BIOS_BUILTIN, 0);
	assert(!p);
	bb_bios_forget();

	/* the classifier itself, on memory */
	unsigned char head[0x200] = {0}, tail[BB_BIOS_TAIL] = {0};
	bb_bios_entry e;
	memcpy(head + 1, "\x00\x08\x3c\x3f", 4);
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x37157331u, &e));
	assert(!strcmp(e.name, "SCPH-1001 (USA)"));   /* no version text: just the region */
	memcpy(tail + BB_BIOS_TAIL - 0xce, "System ROM Version 2.2 12/04/95 A", 34);
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x37157331u, &e) && !strcmp(e.name, "SCPH-1001 (USA, 2.2)"));
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0xFF3EEB8Cu, &e) && !strcmp(e.name, "SCPH-5500 (USA, 2.2)"));
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x3B601FC8u, &e) && e.region == BB_BIOS_REGION_JP);
	head[2] = 0;
	assert(!bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 1, &e));
	memcpy(head + 0x12c, "PS compatible", sizeof("PS compatible") - 1);
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x37157331u, &e));
	assert(!strcmp(e.name, "SCPH-1001 (USA, 2.2)"));
	head[0x12c] = 'X';
	assert(!bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x37157331u, &e));

	/* a BIOS with no retail checksum is named by its file; a retail one keeps its model whatever its file is called */
	head[0x12c] = 'P';
	bb_bios_entry named = {0};
	strcpy(named.file, "ps1/SilentHill.bin");
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x12345678u, &named));
	assert(!strcmp(named.name, "SilentHill.bin (USA, 2.2)"));
	memset(&named, 0, sizeof(named));
	strcpy(named.file, "scph5500_chs.bin");
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x12345678u, &named) && !strcmp(named.name, "scph5500_chs.bin (USA, 2.2)"));
	memset(&named, 0, sizeof(named));
	strcpy(named.file, "ps1/scph1001-patched.bin");
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x37157331u, &named) && !strcmp(named.name, "SCPH-1001 (USA, 2.2)"));
	memset(&named, 0, sizeof(named));
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x12345678u, &named) && !strcmp(named.name, "PlayStation BIOS (USA, 2.2)"));
	/* too long to fit: cut at the end of a character, never past the label's room */
	memset(&named, 0, sizeof(named));
	strcpy(named.file, "ps1/translated-silent-hill-chinese-simplified-v2.bin");
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x12345678u, &named));
	assert(!strcmp(named.name, "translated-silent-hill-chinese.. (USA, 2.2)") && strlen(named.name) < BB_BIOS_NAME_LEN);
	memset(&named, 0, sizeof(named));
	strcpy(named.file, "ps1/");
	for (unsigned i = 0; i < 25; i++) strcat(named.file, "\xc3\xa9");
	assert(bb_bios_classify_ps1(head, sizeof(head), tail, sizeof(tail), 0x12345678u, &named));
	{
		char expected[BB_BIOS_NAME_LEN * 2] = "";
		for (unsigned i = 0; i < 15; i++) strcat(expected, "\xc3\xa9");
		strcat(expected, ".. (USA, 2.2)");
		assert(!strcmp(named.name, expected));   /* whole characters only */
	}

	ps1_file("second-copy.bin", "4.1", " E", 7);
	assert(refresh(BB_BIOS_PS1) == 3);
	for (unsigned i = 0; i < 20; i++) {
		char name[32];
		snprintf(name, sizeof(name), "other-%u.bin", i);
		ps1_file(name, "1.0", " J", i + 10);
	}
	/* A cold Settings scan takes multiple bounded slices with a slow card.
	 * A GBA picker must get past the PS1 images even when no index exists. */
	bb_bios_forget();
	assert(!unlink(index_file));
	track_scan = true;
	tick_step = 2;
	bb_setting_list list = {0};
	bb_bios_choices(BB_BIOS_GBA, BB_BIOS_AUTOMATIC, &list);
	assert(!list.notice && list.count == 3 && tick_ms > 750);
	free(list.items);
	bb_bios_choices(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, &list);
	assert(!list.notice && list.count == 26);
	free(list.items);
	track_scan = false;
	tick_step = entries_seen = 0;
	assert(refresh(BB_BIOS_PS1) == 23);
	before = bb_bios_card_reads();
	bb_bios_forget();
	assert(refresh(BB_BIOS_PS1) == 23 && bb_bios_card_reads() == before);
	bb_bios_forget();

	/* Reserved values in an otherwise matching cache row must be re-read.
	 * A negative cache entry can still use zero without reopening the file. */
	f = fopen(index_file, "w");
	const fixture_record rows[] = {
		index_entry("gba_bios.bin", BB_BIOS_GBA + 1, BB_BIOS_AUTOMATIC),
		index_entry("scph1001.bin", BB_BIOS_PS1 + 1, BB_BIOS_BUILTIN),
		index_entry("notes.bin", 0, 0),
	};
	const uint32_t header[] = {0x35465742, 3, crc32(0, (const Bytef *)rows, sizeof(rows))};
	assert(f && fwrite(header, sizeof(header), 1, f) == 1 && fwrite(rows, sizeof(rows), 1, f) == 1);
	assert(!fclose(f));
	before = bb_bios_card_reads();
	assert(refresh(BB_BIOS_GBA) == 1 && bb_bios_count(BB_BIOS_PS1) == 23);
	assert(bb_bios_card_reads() - before == 25);   /* 24 PS1 files and the GBA file, excluding notes.bin */
	assert(bb_bios_at(BB_BIOS_GBA, 0)->crc > BB_BIOS_BUILTIN);
	for (unsigned i = 0; i < bb_bios_count(BB_BIOS_PS1); i++)
		assert(bb_bios_at(BB_BIOS_PS1, i)->crc > BB_BIOS_BUILTIN);
	bb_bios_forget();

	/* A complete header with a torn payload, or a valid-length wrong checksum, causes a fresh scan. */
	f = fopen(index_file, "wb");
	assert(f && fwrite(header, sizeof(header), 1, f) == 1 && !fclose(f));
	before = bb_bios_card_reads();
	assert(refresh(BB_BIOS_PS1) == 23 && bb_bios_card_reads() - before == 26);
	bb_bios_forget();
	f = fopen(index_file, "rb+");
	assert(f && !fseek(f, 8, SEEK_SET));
	int byte = fgetc(f);
	assert(byte != EOF && !fseek(f, 8, SEEK_SET) && fputc(byte ^ 1, f) != EOF && !fclose(f));
	before = bb_bios_card_reads();
	assert(refresh(BB_BIOS_PS1) == 23 && bb_bios_card_reads() - before == 26);
	bb_bios_forget();

	for (unsigned i = 0; i < 520; i++) {
		char name[32];
		snprintf(name, sizeof(name), "unrelated-%u", i);
		junk_file(name, 0);
	}
	track_scan = true;
	bb_bios_settings_begin();
	assert(!entries_seen);
	bb_bios_refresh();
	assert(entries_seen == 512);
	entries_seen = 0;
	tick_step = 500;
	bb_bios_refresh();
	assert(entries_seen == 1);
	track_scan = false;
	bb_bios_forget();

	assert(test_rmtree(saved_dir) == 0);
	puts("PASS: BIOS catalogue names, order, memory, choices and automatic pick");
	return 0;
}
