/* The Game Boy Advance BIOS choice: kept per system and per game in the shared profile store, shown on the row, and
 * what a start reads. Dummy files. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include "bb_bios.h"
#include "bb_profile.h"
#include "gba_bios_choice.h"

static void gba_file(const char *path, unsigned seed)
{
	unsigned char img[16384];
	for (size_t i = 0; i < sizeof(img); i++) img[i] = (unsigned char)(i * 3 + seed);
	img[0] = 0x18;
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(img, 1, sizeof(img), f) == sizeof(img));
	fclose(f);
}

int main(void)
{
	char dir[] = "gba-bios-XXXXXX";
	assert(mkdtemp(dir) && !chdir(dir));
	mkdir("sdmc:", 0700); mkdir("sdmc:/3ds", 0700); mkdir("sdmc:/3ds/BreadBox", 0700); mkdir("bios", 0700);
	bb_bios_set_paths("bios", "bios-index.bin");

	/* no file: Automatic and Built-in only; a game with no choice starts "auto" */
	gba_bios_choice_open(NULL);
	assert(!strcmp(gba_bios_choice_label(), "Automatic") && !gba_bios_choice_changed());
	assert(gba_bios_choice_change(1) && !strcmp(gba_bios_choice_label(), "Built-in") && gba_bios_choice_changed());
	assert(gba_bios_choice_change(1) && !strcmp(gba_bios_choice_label(), "Automatic") && !gba_bios_choice_changed());   /* back to the default keeps no entry */
	gba_bios_choice_close();
	assert(bb_bios_loaded());
	gba_bios_choice_begin("GBA-ONE");
	assert(gba_bios_choice_at_launch() == BB_BIOS_AUTOMATIC);

	/* the system says Built-in; a game with the file says its own */
	gba_bios_choice_open(NULL);
	assert(gba_bios_choice_change(1));
	gba_bios_choice_close();
	gba_bios_choice_begin("GBA-ONE");
	assert(gba_bios_choice_at_launch() == BB_BIOS_BUILTIN);   /* inherited by every game */
	gba_file("bios/gba_bios.bin", 1);
	gba_bios_choice_open("GBA-ONE");
	assert(!strcmp(gba_bios_choice_label(), "Built-in") && !gba_bios_choice_changed());   /* from the system: no exception */
	assert(gba_bios_choice_change(1) && !strcmp(gba_bios_choice_label(), "Other GBA BIOS") && gba_bios_choice_changed());
	gba_bios_choice_close();
	unsigned reads = bb_bios_card_reads();
	const uint32_t crc = bb_bios_at(BB_BIOS_GBA, 0)->crc;
	gba_bios_choice_begin("GBA-ONE");
	assert(gba_bios_choice_at_launch() == crc && bb_bios_card_reads() == reads);
	gba_bios_choice_begin("GBA-TWO");
	assert(gba_bios_choice_at_launch() == BB_BIOS_BUILTIN);   /* another game keeps the system's */
	/* it survives a reopen, and X (clear) goes back to inheriting */
	gba_bios_choice_open("GBA-ONE");
	assert(!strcmp(gba_bios_choice_label(), "Other GBA BIOS") && gba_bios_choice_changed());
	assert(bb_bios_card_reads() == reads);  /* current metadata reuses the checksum */
	assert(gba_bios_choice_clear() && !strcmp(gba_bios_choice_label(), "Built-in") && !gba_bios_choice_changed());
	assert(gba_bios_choice_change(1) && gba_bios_choice_change(-1));
	gba_bios_choice_close();
	gba_bios_choice_open("GBA-ONE");
	assert(!strcmp(gba_bios_choice_label(), "Built-in") && gba_bios_choice_changed());
	gba_bios_choice_close();

	/* the picked file is gone from the card: Automatic with one line, the choice kept */
	gba_bios_choice_open("GBA-ONE");
	assert(gba_bios_choice_change(1));   /* Built-in -> the file */
	assert(!strcmp(gba_bios_choice_label(), "Other GBA BIOS"));
	gba_bios_choice_close();
	/* The explicit setting predates the index, so open verifies only the launch file. */
	bb_bios_forget();
	assert(!unlink("bios-index.bin"));
	gba_bios_choice_open("GBA-ONE");
	assert(!strcmp(gba_bios_choice_label(), "Other GBA BIOS") && bb_bios_card_reads() == ++reads);
	gba_bios_choice_close();

	/* Same size and timestamp can leave the cached label until the launch
	 * verifies the bytes. The label check does not open the BIOS again. */
	struct stat initial;
	assert(!stat("bios/gba_bios.bin", &initial));
	gba_file("bios/gba_bios.bin", 2);
	struct utimbuf unchanged = {initial.st_atime, initial.st_mtime};
	assert(!utime("bios/gba_bios.bin", &unchanged));
	gba_bios_choice_open("GBA-ONE");
	assert(!strcmp(gba_bios_choice_label(), "Other GBA BIOS") && bb_bios_card_reads() == reads);
	gba_bios_choice_close();

	gba_file("bios/gba_bios.bin", 2);
	struct utimbuf changed = {1100000000, 1100000000};
	assert(!utime("bios/gba_bios.bin", &changed));
	gba_bios_choice_open("GBA-ONE");
	assert(!strcmp(gba_bios_choice_label(), "Missing file") && bb_bios_card_reads() == ++reads);
	gba_bios_choice_close();

	assert(!unlink("bios/gba_bios.bin"));
	gba_bios_choice_begin("GBA-ONE");
	assert(gba_bios_choice_at_launch() == crc && bb_bios_card_reads() == reads);
	gba_bios_choice_open("GBA-ONE");
	assert(!strcmp(gba_bios_choice_label(), "Missing file") && gba_bios_choice_changed());
	assert(bb_bios_card_reads() == reads);  /* missing is determined without reading or scanning */
	assert(gba_bios_choice_change(1));     /* the BIOS action refreshes its choices */
	assert(bb_bios_count(BB_BIOS_GBA) == 0);
	gba_bios_choice_close();

	/* A scan recognizes uppercase FAT names. After removal, checking the
	 * canonical name invalidates the uppercase cached entry as well. */
	gba_file("bios/GBA_BIOS.BIN", 1);
	bb_bios_refresh();
	assert(bb_bios_at(BB_BIOS_GBA, 0)->crc == crc);
	gba_bios_choice_open("GBA-ONE");
	assert(gba_bios_choice_clear() && gba_bios_choice_change(1));
	gba_bios_choice_close();
	gba_bios_choice_begin("GBA-ONE");
	assert(gba_bios_choice_at_launch() == crc);
	assert(!unlink("bios/GBA_BIOS.BIN"));
	reads = bb_bios_card_reads();
	gba_bios_choice_open("GBA-ONE");
	assert(!strcmp(gba_bios_choice_label(), "Missing file") && bb_bios_card_reads() == reads);
	gba_bios_choice_close();

	/* a bad game identity cannot write: the row refuses instead of touching another game's file */
	gba_bios_choice_open("../bad");
	assert(!gba_bios_choice_change(1));
	gba_bios_choice_close();
	bb_bios_forget();
	puts("PASS: GBA Settings checks explicit BIOS with empty, current, replaced and missing cache entries");
	return 0;
}
