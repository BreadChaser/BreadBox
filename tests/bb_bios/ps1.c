/* The PlayStation's BIOS choice at launch: what the core is told (names and folder) for each choice, where a game's
 * and the system's choices are kept, and the one line when the picked file is gone. Dummy BIOS files only. */
#define TEST_TMPDIR_RMTREE
#include <assert.h>
static void undo_quick_load(void){assert(0);}
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include "test_tmpdir.h"
#include "../../core/libpcsxcore/psxcommon.h"
#include "../../core/libpcsxcore/r3000a.h"
#include "bb_bios.h"
#include "ps1_bios.h"
#include "bb_save.h"
#include "bb_loading.h"

/* Hold the real serial queue behind a progress write until the UI ticks.
 * The catalogue may not jump the write or return before the scan ends. */
#include <stdatomic.h>
static atomic_bool release_write, written;
static unsigned ticks, reports;
static void queue_barrier(void *arg)
{
 (void)arg;
 while(!atomic_load(&release_write))usleep(1000);
}
static void progress_write(void *arg)
{
 (void)arg;
 atomic_store(&written,true);
}
void bb_loading_report(unsigned at,unsigned limit,unsigned ms,bool cancel)
{
 assert(!cancel && at==330 && limit==360 && ms==750);
 reports++;
}
void bb_loading_tick(bool cancel)
{
 assert(!cancel);
 if(++ticks==3)atomic_store(&release_write,true);
 usleep(1000);
}

PcsxConfig Config;
psxRegisters psxRegs;
static unsigned char loaded_bios[524288];
static bool in_game;
static unsigned replaced_at_load;
static char folder[700];
static char game_value[16], system_value[16], alert[96];
static struct { char names[3][64], dir[512]; int calls; } real;
void __real_psxMemReset(void)
{
	real.calls++;
	memcpy(real.names, Config.Bios, sizeof(real.names));
	snprintf(real.dir, sizeof(real.dir), "%s", Config.BiosDir);
	char path[800];
	snprintf(path, sizeof(path), "%s/%s", folder, Config.Bios[0]);
	FILE *f = Config.Bios[0][0] ? fopen(path, "rb") : NULL;
	Config.HLE = !f || fread(loaded_bios, 1, sizeof(loaded_bios), f) != sizeof(loaded_bios);
	if (f) fclose(f);
	if (!Config.HLE && replaced_at_load) {
		/* Model distinct bytes appearing after each catalogue pass. */
		loaded_bios[sizeof(loaded_bios) - 1] ^= replaced_at_load--;
	}
	psxRegs.ptrs.psxR = loaded_bios;
}
bool config_in_game(void) { return in_game; }
const char *gamecfg_get(const char *key) { assert(!strcmp(key, "o.bios")); return game_value[0] ? game_value : NULL; }
void gamecfg_set(const char *key, const char *value) { assert(!strcmp(key, "o.bios")); snprintf(game_value, sizeof(game_value), "%s", value); }
const char *config_core_override(const char *key) { assert(!strcmp(key, "pcsx_rearmed_bios")); return system_value[0] ? system_value : NULL; }
void config_set_user_core_override(const char *key, const char *value) { assert(!strcmp(key, "pcsx_rearmed_bios")); snprintf(system_value, sizeof(system_value), "%s", value); }
void emu_osd_alert(const char *text) { snprintf(alert, sizeof(alert), "%s", text); }
void log_printf(const char *fmt, ...) { (void)fmt; }
void (*bb_session_undo)(void);
void __wrap_psxMemReset(void);
void __wrap_gamecfg_load(const char *name);
void __real_gamecfg_load(const char *name){assert(name);}
static bool bounded_listing, renamed_in_prefix;
static unsigned visited;
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir)
{
	assert(atomic_load(&written));
	if (!bounded_listing) return __real_readdir(dir);
	static struct dirent entry;
	strcpy(entry.d_name, visited++ == 0 ? "scph1001.bin" :
	                     visited == 513 ? "renamed.bin" :
	                     visited == 2 && renamed_in_prefix ? "reshuffled.bin" :
	                     visited == 3 && renamed_in_prefix ? "second-eu.bin" : "unrelated.txt");
	return &entry;
}
static char root[600], index_file[760];
static void ps1_file(const char *name, const char *mark, unsigned seed)
{
	static unsigned char img[524288];
	for (size_t i = 0; i < sizeof(img); i++) img[i] = (unsigned char)((i * 7u + seed) >> 2);
	memcpy(img + 1, "\x00\x08\x3c\x3f", 4);
	memcpy(img + 0x7ff51, mark, 2);
	char path[1000];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(img, 1, sizeof(img), f) == sizeof(img));
	fclose(f);
}
static void launch(unsigned region)
{
	memset(&real, 0, sizeof(real));
	alert[0] = 0;
	Config.PsxRegion = (u8)(region == BB_BIOS_REGION_US ? BB_BIOS_REGION_JP : BB_BIOS_REGION_US);
	snprintf(Config.BiosDir, sizeof(Config.BiosDir), "scanned-by-the-core");
	strcpy(Config.Bios[0], "left-by-the-core.bin");
	ps1_bios_launch_scope(true);
	__wrap_gamecfg_load("test");
 assert(atomic_load(&written));
	Config.PsxRegion = (u8)region;
	bb_session_undo=undo_quick_load;
	__wrap_psxMemReset();
	assert(!bb_session_undo);
	ps1_bios_launch_scope(false);
	assert(real.calls >= 1 && real.calls <= 3);
}

int main(void)
{
	assert(test_mkdtemp(root, sizeof(root), "ps1bios"));
	snprintf(folder, sizeof(folder), "%s/bios", root);
	snprintf(index_file, sizeof(index_file), "%s/index.bin", root);
	assert(!mkdir(folder, 0777));
	bb_bios_set_paths(folder, index_file);

	bb_later(BB_JOB_HANDS,queue_barrier,NULL);
	bb_later(BB_JOB_STATE,progress_write,NULL);
	/* no file at all: the core gets no name, its own built-in BIOS, whatever it found by itself */
	launch(BB_BIOS_REGION_US);
	assert(!real.names[0][0] && !real.names[1][0] && !real.names[2][0] && !alert[0]);
	assert(bb_bios_loaded());
 assert(reports==1 && ticks>=3);

	ps1_file("scph1001.bin", "  ", 1);
	ps1_file("eu.bin", " E", 2);
	bb_bios_refresh();
	launch(BB_BIOS_REGION_US);   /* Automatic: the disc's region first */
	assert(!strcmp(real.names[0], "scph1001.bin") && !real.names[2][0] && !strcmp(real.dir, folder));
	unsigned reads = bb_bios_card_reads();
	launch(BB_BIOS_REGION_EU);
	assert(bb_bios_card_reads() == reads);
	assert(!strcmp(real.names[0], "eu.bin"));

	/* a choice for the system, then one for a game over it, each kept where it belongs */
	bb_bios_refresh();
	int eu = (int)bb_bios_at(BB_BIOS_PS1, 1)->crc;
	bb_bios_forget();
	assert(ps1_bios_choice(false) == BB_BIOS_AUTOMATIC && ps1_bios_choice(true) == BB_BIOS_AUTOMATIC);
	ps1_bios_store(false, BB_BIOS_BUILTIN);
	assert(!strcmp(system_value, "HLE") && !game_value[0]);
	assert(ps1_bios_choice(false) == BB_BIOS_BUILTIN && ps1_bios_choice(true) == BB_BIOS_BUILTIN);   /* a game inherits it */
	in_game = true;
	launch(BB_BIOS_REGION_US);
	assert(!real.names[0][0] && !real.names[1][0]);   /* Built-in: no file, even with files on the card */
	ps1_bios_store(true, eu);
	assert(strlen(game_value) == 8 && ps1_bios_choice(true) == eu && ps1_bios_choice(false) == BB_BIOS_BUILTIN);
	launch(BB_BIOS_REGION_US);
	assert(!strcmp(real.names[0], "eu.bin"));   /* the game's file, whatever its disc's region */
	bb_bios_forget();
	ps1_bios_store(true, BB_BIOS_BUILTIN);
	strcpy(Config.Bios[0], "left-by-the-core.bin");
	bb_session_undo=undo_quick_load;
	__wrap_psxMemReset();
	assert(!bb_session_undo);
	assert(!Config.HLE && !strcmp(real.names[0], "eu.bin") && !bb_bios_loaded());
	replaced_at_load = 1;
	bb_session_undo=undo_quick_load;
	__wrap_psxMemReset();
	assert(!bb_session_undo);
	assert(Config.HLE && !replaced_at_load && !bb_bios_loaded());
	ps1_bios_store(true, eu);
	in_game = false;
	launch(BB_BIOS_REGION_US);
	assert(!real.names[0][0]);   /* outside a game only the system's choice counts */

	/* the picked file is gone: Automatic, once said, and the stored choice stays */
	in_game = true;
	bb_bios_refresh();   /* the in-memory snapshot still names the old path when the launch starts */
	char gone[1000];
	snprintf(gone, sizeof(gone), "%s/eu.bin", folder);
	char renamed[1000];
	snprintf(renamed, sizeof(renamed), "%s/renamed.bin", folder);
	assert(!rename(gone, renamed));
	assert(!strcmp(bb_bios_resolve(BB_BIOS_PS1, eu, BB_BIOS_REGION_US)->file, "eu.bin"));
	launch(BB_BIOS_REGION_US);
	assert(!strcmp(real.names[0], "renamed.bin") && !alert[0]);

	/* Refuse both changes between checking and loading, then start with Built-in. */
	replaced_at_load = 2;
	launch(BB_BIOS_REGION_US);
	assert(!replaced_at_load && real.calls == 3 && Config.HLE && !real.names[0][0]);
	assert(strstr(alert, "Using Automatic") && strlen(game_value) == 8);
	launch(BB_BIOS_REGION_US);
	assert(!strcmp(real.names[0], "renamed.bin") && !alert[0]);

	/* The same name, size, and timestamp can now refer to different firmware. */
	struct stat st;
	assert(!stat(renamed, &st));
	ps1_file("renamed.bin", " E", 12);
	const struct utimbuf dates = {st.st_atime, st.st_mtime};
	assert(!utime(renamed, &dates));
	launch(BB_BIOS_REGION_US);
	assert(!strcmp(real.names[0], "scph1001.bin") && strstr(alert, "not on the SD card") && strlen(game_value) == 8);
	assert(!unlink(renamed));

	/* A refresh sees the alternate first, but the selected name is beyond
	 * the 512-entry limit. Keep and verify the cached name on this launch. */
	ps1_file("renamed.bin", " E", 2);
	bb_bios_refresh();
	bounded_listing = true;
	bb_bios_settings_begin();
	visited = 0;
	bb_bios_step(BB_BIOS_PS1, eu, 1);
	assert(visited == 512);
	assert(!strcmp(bb_bios_resolve(BB_BIOS_PS1, eu, BB_BIOS_REGION_US)->file, "renamed.bin"));
	visited = 0;
	reads = bb_bios_card_reads();
	launch(BB_BIOS_REGION_US);
	assert(visited == 512 && bb_bios_card_reads() == reads + 1);
	assert(!strcmp(real.names[0], "renamed.bin") && !alert[0]);
	char reshuffled[1000];
	snprintf(reshuffled, sizeof(reshuffled), "%s/reshuffled.bin", folder);
	assert(!rename(renamed, reshuffled));
	ps1_file("second-eu.bin", " E", 2);
	renamed_in_prefix = true;
	visited = 0;
	bb_bios_refresh();
	const bb_bios_entry *first = bb_bios_resolve(BB_BIOS_PS1, eu, BB_BIOS_REGION_EU);
	const bb_bios_entry *second = bb_bios_resolve_other(BB_BIOS_PS1, eu, BB_BIOS_REGION_EU, first);
	assert(visited == 512 && first && second && first->crc == (uint32_t)eu && second->crc == first->crc);
	assert(!strcmp(first->file, "reshuffled.bin") && !strcmp(second->file, "second-eu.bin"));
	assert(!strcmp(bb_bios_label(BB_BIOS_PS1, eu), first->name));
	ps1_bios_store(true, BB_BIOS_AUTOMATIC);
	visited = 0;
	launch(BB_BIOS_REGION_EU);
	assert(visited == 512 && !strcmp(real.names[0], "reshuffled.bin") && !alert[0]);
	assert(!unlink(reshuffled));
	visited = 0;
	launch(BB_BIOS_REGION_EU);
	assert(visited == 512 && !strcmp(real.names[0], "second-eu.bin") && !alert[0]);
	snprintf(reshuffled, sizeof(reshuffled), "%s/second-eu.bin", folder);
	assert(!unlink(reshuffled));
	visited = 0;
	launch(BB_BIOS_REGION_EU);
	assert(visited == 512 && real.calls == 1 && !Config.HLE && !alert[0]);
	assert(!strcmp(real.names[0], "scph1001.bin"));
	ps1_bios_store(true, eu);
	bb_bios_forget();
	bb_bios_settings_begin();
	assert(!strcmp(bb_bios_resolve(BB_BIOS_PS1, eu, BB_BIOS_REGION_US)->file, "renamed.bin"));
	renamed_in_prefix = false;
	visited = 0;
	launch(BB_BIOS_REGION_US);
	assert(!strcmp(real.names[0], "scph1001.bin") && strstr(alert, "BIOS search incomplete"));
	assert(!strcmp(bb_bios_label(BB_BIOS_PS1, eu), "Search incomplete"));
	bounded_listing = false;
	puts("PASS: PlayStation capped refresh keeps alternate paths, falls back to US after both EU paths disappear, and preserves the disk index");

	/* A modified BIOS in bios/ps1/ is picked by its file name and reaches the core by its path under the BIOS folder. */
	char sub[800];
	snprintf(sub, sizeof(sub), "%s/ps1", folder);
	assert(!mkdir(sub, 0777));
	ps1_file("ps1/Silent Hill.bin", "  ", 40);   /* a space in the name goes through the cache and the core's path alike */
	ps1_file("ps1/scph1001.bin", "  ", 1);   /* the same bytes as the flat file: one choice */
	bb_bios_forget();
	bb_bios_settings_begin();
	bb_bios_refresh();
	const bb_bios_entry *silent = NULL;
	for (unsigned i = 0; i < bb_bios_count(BB_BIOS_PS1); i++) {
		const bb_bios_entry *e = bb_bios_at(BB_BIOS_PS1, i);
		assert(strcmp(e->file, "ps1/scph1001.bin"));
		if (!strcmp(e->file, "ps1/Silent Hill.bin")) silent = e;
	}
	assert(silent && !strcmp(silent->name, "Silent Hill.bin (USA)") && !strcmp(bb_bios_label(BB_BIOS_PS1, (int)silent->crc), silent->name));
	in_game = true;
	ps1_bios_store(true, (int)silent->crc);
	launch(BB_BIOS_REGION_EU);
	assert(!Config.HLE && !strcmp(real.names[0], "ps1/Silent Hill.bin") && !strcmp(real.dir, folder) && !alert[0]);
	assert(strlen(Config.Bios[0]) < sizeof(Config.Bios[0]));
	/* a reset in the same session reuses it, a file gone from its folder falls back to Automatic and says so */
	bb_session_undo = undo_quick_load;
	__wrap_psxMemReset();
	assert(!Config.HLE && !strcmp(real.names[0], "ps1/Silent Hill.bin"));
	char silent_path[1000];
	snprintf(silent_path, sizeof(silent_path), "%s/ps1/Silent Hill.bin", folder);
	assert(!unlink(silent_path));
	launch(BB_BIOS_REGION_US);
	assert(strstr(alert, "not on the SD card") && real.names[0][0] && strncmp(real.names[0], "ps1/Silent Hill", 14));
	assert(!unlink((snprintf(silent_path, sizeof(silent_path), "%s/ps1/scph1001.bin", folder), silent_path)) && !rmdir(sub));
	in_game = false;

	/* Equal version text and equal leaf names must not decide which bytes are loaded. */
	assert(!mkdir(sub, 0777));
	ps1_file("日本語.bin", " J", 72);
	ps1_file("ps1/日本語.bin", " J", 73);
	bb_setting_list choices = {0};
	bb_bios_choices(BB_BIOS_PS1, BB_BIOS_BUILTIN, &choices);
	assert(choices.current == 1);
	int flat = 0, nested = 0;
	for (int i = 2; i < choices.count; i++) {
		if (!strcmp(choices.items[i].label, "日本語.bin")) flat = choices.items[i].value;
		if (!strcmp(choices.items[i].label, "ps1/日本語.bin")) nested = choices.items[i].value;
	}
	free(choices.items);
	assert(flat && nested && flat != nested);
	ps1_bios_store(false, flat);
	ps1_bios_store(true, nested);
	launch(BB_BIOS_REGION_US);
	assert(!alert[0] && !strcmp(real.names[0], "日本語.bin") && loaded_bios[0] == (72 >> 2));
	in_game = true;
	launch(BB_BIOS_REGION_US);
	assert(!alert[0] && !strcmp(real.names[0], "ps1/日本語.bin") && loaded_bios[5] == ((5 * 7 + 73) >> 2));
	bb_bios_choices(BB_BIOS_PS1, ps1_bios_choice(true), &choices);
	assert(choices.current >= 2 && !strcmp(choices.items[choices.current].label, "ps1/日本語.bin"));
	free(choices.items);
	ps1_bios_store(false, BB_BIOS_BUILTIN);

	/* a damaged stored value is Automatic */
	snprintf(game_value, sizeof(game_value), "garbage");
	assert(ps1_bios_choice(true) == BB_BIOS_BUILTIN);   /* an unreadable override falls back to the system */

	bb_bios_forget();
	bb_save_settle();
	assert(test_rmtree(root) == 0);
	puts("PASS: PlayStation BIOS choice reaches the core, per game over per system");
	return 0;
}
