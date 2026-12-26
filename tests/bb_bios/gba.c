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

	/* A BIOS in bios/gba/ is a choice under its own path; the launch is told which file to read, and it is the flat
	 * gba_bios.bin (so no path) whenever that has the same contents. */
	assert(!mkdir("bios/gba", 0700));
	gba_file("bios/gba/custom.bin", 7);
	gba_bios_choice_open("GBA-THREE");
	assert(!strcmp(gba_bios_choice_label(), "Built-in") && gba_bios_choice_change(1));
	assert(!strcmp(gba_bios_choice_label(), "gba/custom.bin") && gba_bios_choice_changed());
	gba_bios_choice_close();
	reads = bb_bios_card_reads();
	gba_bios_choice_begin("GBA-THREE");
	assert(gba_bios_choice_at_launch() > BB_BIOS_BUILTIN && !strcmp(gba_bios_choice_file_at_launch(), "gba/custom.bin"));
	gba_bios_choice_open("GBA-THREE");   /* the cached file is checked by its date and size, not read again */
	assert(!strcmp(gba_bios_choice_label(), "gba/custom.bin") && bb_bios_card_reads() == reads);
	gba_bios_choice_close();
	gba_bios_choice_begin("GBA-TWO");   /* another game keeps the system's choice and needs no file */
	assert(gba_bios_choice_at_launch() == BB_BIOS_BUILTIN && !gba_bios_choice_file_at_launch());
	gba_file("bios/gba_bios.bin", 7);
	bb_bios_refresh();
	assert(bb_bios_count(BB_BIOS_GBA) == 1 && !strcmp(bb_bios_at(BB_BIOS_GBA, 0)->name, "Other GBA BIOS"));
	gba_bios_choice_begin("GBA-THREE");
	assert(gba_bios_choice_at_launch() > BB_BIOS_BUILTIN && !gba_bios_choice_file_at_launch());
	/* The remembered list is gone, stale or from an older build: the launch and the Settings page still find the file that
	 * is on the card (one listing of the folders), and a current list costs no listing. */
	assert(!unlink("bios/gba_bios.bin"));
	const uint32_t custom_crc = gba_bios_choice_at_launch();
	for (unsigned round = 0; round < 3; round++) {
		bb_bios_forget();
		if (round == 0) assert(!unlink("bios-index.bin"));
		if (round == 1) {   /* an index of the older format */
			FILE *old = fopen("bios-index.bin", "wb");
			const uint32_t header[3] = {0x34465742, 0, 0};
			assert(old && fwrite(header, sizeof(header), 1, old) == 1 && !fclose(old));
		}
		if (round == 2) assert(!rename("bios/gba/custom.bin", "bios/gba/renamed.bin"));   /* same contents, other name */
		gba_bios_choice_begin("GBA-THREE");
		assert(gba_bios_choice_at_launch() == custom_crc);
		const char *file = gba_bios_choice_file_at_launch();
		assert(file && !strcmp(file, round == 2 ? "gba/renamed.bin" : "gba/custom.bin"));
		bb_bios_forget();
		gba_bios_choice_open("GBA-THREE");
		assert(!strcmp(gba_bios_choice_label(), round == 2 ? "gba/renamed.bin" : "gba/custom.bin"));
		gba_bios_choice_close();
	}
	reads = bb_bios_card_reads();
	gba_bios_choice_begin("GBA-THREE");
	assert(!strcmp(gba_bios_choice_file_at_launch(), "gba/renamed.bin") && bb_bios_card_reads() == reads);   /* current list: nothing read */
	/* a file that is really gone is still just missing */
	assert(!unlink("bios/gba/renamed.bin"));
	assert(!gba_bios_choice_file_at_launch());
	assert(!rmdir("bios/gba"));
	bb_bios_refresh();
	assert(bb_bios_count(BB_BIOS_GBA) == 0);


	/* A opens a complete list even when the current value is inherited. */
	assert(!mkdir("bios/gba", 0700));
	for (unsigned i = 0; i <= BB_BIOS_LIST_MAX; i++) {
		char path[80];
		snprintf(path, sizeof(path), "bios/gba/翻訳-long-common-prefix-for-all-files-%03u.bin", i);
		gba_file(path, i + 10);
		if (i != 11 && i != 31 && i != BB_BIOS_LIST_MAX) continue;
		gba_bios_choice_open("GBA-MANY");
		bb_settings_row row = {0};
		gba_bios_choice_row(true, &row);
		bb_setting_list list = {0};
		row.choices(&list);
		assert(list.count == (int)(i == BB_BIOS_LIST_MAX ? i : i + 1) + 2);
		assert(!!list.notice == (i == BB_BIOS_LIST_MAX));
		assert(!strcmp(list.items[0].label, "Automatic") && !strcmp(list.items[1].label, "Built-in"));
		if (i == 11) assert(list.current == 1);
		else assert(list.current >= 2 || list.notice);
		for (int j = 2; j < list.count; j++) {
			assert(strstr(list.items[j].label, "翻訳"));
			for (int k = 2; k < j; k++) assert(strcmp(list.items[j].label, list.items[k].label));
		}
		const bb_setting_option last = list.items[list.count - 1];
		char picked[64];
		strcpy(picked, last.label);
		list.apply(last.value);
		free(list.items);
		gba_bios_choice_close();
		gba_bios_choice_begin("GBA-MANY");
		assert(gba_bios_choice_at_launch() == (uint32_t)last.value);
		assert(!strcmp(gba_bios_choice_file_at_launch(), picked));
		gba_bios_choice_begin("GBA-TWO");
		assert(gba_bios_choice_at_launch() == BB_BIOS_BUILTIN);
	}

	/* a bad game identity cannot write: the row refuses instead of touching another game's file */
	gba_bios_choice_open("../bad");
	assert(!gba_bios_choice_change(1));
	gba_bios_choice_close();
	bb_bios_forget();
	puts("PASS: GBA Settings checks explicit BIOS with empty, current, replaced and missing cache entries");
	return 0;
}
