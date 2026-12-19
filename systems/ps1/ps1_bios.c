#include "bb_session_undo.h"
// Which BIOS a PlayStation game starts with. The app selects the file at launch from the player's choice
// for the game (Automatic, Built-in, or one
// of the files in the catalogue, bb_bios.h), and tells the core the one file to load: psxMemReset is wrapped at
// the final link (like LoadMcd, cards.c) and sets the core's BIOS names before the real call. Built-in is the
// core's own path with no names. The core's sources and its code layout stay as they are.
// A save state brings the BIOS it was made with (the whole image and the built-in flag are in the state), so a
// choice changed later only applies to the next start from the beginning, never to a Continue point or postcard.
#include <stdio.h>
#include <string.h>
#include <zlib.h>
#include "../../core/libpcsxcore/psxcommon.h"
#include "ps1_bios_signature.h"
#include "../../core/libpcsxcore/r3000a.h"
#include "bb_bios.h"
#include "bb_paths.h"
#include "app_config.h"
#include "gamecfg.h"
#include "app_log.h"
#include "cold_code.h"
#include "ps1_bios.h"
#include "ui_words.h"
void __real_psxMemReset(void);
void __real_gamecfg_load(const char *name);
void emu_osd_alert(const char *text);   /* emu.c: shown above everything else */

static struct {
	char file[sizeof(Config.Bios[0])];
	uint32_t crc;
} active_bios BB_LATE_BSS;
static struct {
	const bb_bios_entry *initial[3], *alternate[3];
	unsigned choice, failed_crc[2];
	bool prepare, pending, incomplete;
} boot_bios BB_LATE_BSS;
static const char missing_bios[] BB_MENU_CONST =
	"The BIOS you picked is not on the SD card. Using Automatic.";
static const char incomplete_bios[] BB_MENU_CONST =
	"BIOS search incomplete. Using Automatic.";
static const char game_key[] BB_MENU_CONST = "o.bios";
static const char system_key[] BB_MENU_CONST = "pcsx_rearmed_bios";
const char bb_bios_continue_hint[] BB_MENU_CONST = UI_CONTINUE_BIOS_NOTE;

/* The stored choice: a game's own (games/<game>.ini "o.bios"), else the system's, else Automatic. game: look at the
 * game scope (a game is open); false reads the system value only. */
BB_MENU_CODE int ps1_bios_choice(bool game)
{
	int value = BB_BIOS_AUTOMATIC;
	const char *text = game ? gamecfg_get(game_key) : NULL;
	if (bb_bios_from_text(text, &value)) return value;
	bb_bios_from_text(config_core_override(system_key), &value);
	return value;
}

BB_MENU_CODE const char *ps1_bios_continue_note(void)
{
	return boot_bios.choice == BB_BIOS_AUTOMATIC ? NULL : bb_bios_continue_hint;
}

BB_MENU_CODE void ps1_bios_store(bool game, int value)
{
	char text[9];
	if (game) gamecfg_set(game_key, bb_bios_to_text(value, text));
	else config_set_user_core_override(system_key, bb_bios_to_text(value, text));
}

BB_MENU_CODE const char *ps1_bios_row_value(bool game) { return bb_bios_label(BB_BIOS_PS1, ps1_bios_choice(game)); }
BB_MENU_CODE void ps1_bios_change(bool game, int direction) { ps1_bios_store(game, bb_bios_step(BB_BIOS_PS1, ps1_bios_choice(game), direction)); }
BB_MENU_CODE bool ps1_bios_overridden(void) { return gamecfg_get(game_key) != NULL; }

static BB_MENU_CODE bool load_pick(const char *file, uint32_t verify)
{
	for (unsigned i = 0; i < sizeof(Config.Bios) / sizeof(*Config.Bios); i++)
		Config.Bios[i][0] = 0;
	if (file) {
#ifdef __3DS__
		_Static_assert(sizeof(BBP_BIOS_DIR) <= sizeof(Config.BiosDir), "BIOS folder fits the core configuration");
		strcpy(Config.BiosDir, BBP_BIOS_DIR);
#else
		snprintf(Config.BiosDir, sizeof(Config.BiosDir), "%s", bb_bios_folder());
#endif
		strcpy(Config.Bios[0], file);
	}
	__real_psxMemReset();
	return !file || (!Config.HLE && (!verify || crc32(0, psxRegs.ptrs.psxR, PSX_BIOS_BYTES) == verify));
}

static inline bool load_entry(const bb_bios_entry *file)
{
	return load_pick(file ? file->file : NULL, file ? file->crc : 0);
}

static BB_MENU_CODE void reset_with_choice(void)
{
	unsigned region = Config.PsxRegion;
	if (region > BB_BIOS_REGION_EU) region = BB_BIOS_REGION_US;
	const bb_bios_entry *file = boot_bios.initial[region];
	if (!load_entry(file)) {
		boot_bios.failed_crc[0] = file->crc;
		file = boot_bios.alternate[region];
		if (!load_entry(file)) {
			boot_bios.failed_crc[1] = file->crc;
			if (!Config.HLE) load_pick(NULL, 0);
			file = NULL;
		}
	}
	if (file) {
		strcpy(active_bios.file, file->file);
		active_bios.crc = file->crc;
	}
	bool missing = boot_bios.choice > BB_BIOS_BUILTIN && (!file || file->crc != boot_bios.choice);
	log_printf("bios: %s%s\n", file ? file->name : "built-in", missing ? (boot_bios.incomplete ? " (search incomplete)" : " (chosen file missing)") : "");
	if (missing) emu_osd_alert(boot_bios.incomplete ? incomplete_bios : missing_bios);
}

/* The core determines the region immediately before resetting. Its reset
 * consumes the launch snapshot once, then uses only the cached name and CRC. */
BB_MENU_CODE void __wrap_psxMemReset(void)
{
	/* The core has accepted a reset. Pause owns its safety copy now. */
	bb_session_undo = NULL;
	if (boot_bios.pending) {
		boot_bios.pending = false;
		reset_with_choice();
		return;
	}
	const char *file = active_bios.file[0] ? active_bios.file : NULL;
	if (!load_pick(file, active_bios.crc) && !Config.HLE) load_pick(NULL, 0);
}

BB_MENU_CODE void ps1_bios_launch_scope(bool entering)
{
	if (entering) active_bios.file[0] = '\0';
	boot_bios.prepare = entering;
	boot_bios.pending = false;
}

#if defined(__3DS__) || defined(BB_TEST_BIOS_LOAD)
#include "bb_loading.h"
#include "bb_save.h"
#ifdef __3DS__
#include <3ds.h>
#endif

/* The catalog owns its cache for the entire scan. Only the caller resolves
 * regions, after the task's release/acquire handoff. No UI, settings, card
 * decision or core reset on the reader. The scan keeps its 750 ms deadline. */
static BB_MENU_CODE void scan_catalog(void *unused)
{
 (void)unused;
 boot_bios.incomplete = !bb_bios_prepare_launch(BB_BIOS_PS1, boot_bios.choice);
}
#endif

static PSX3D_COLD void prepare_launch(void)
{
	for (unsigned i = 0; i < 2; i++)
		if (boot_bios.failed_crc[i]) bb_bios_recheck_file(boot_bios.failed_crc[i]);
	memset(&boot_bios, 0, sizeof(boot_bios));
	int choice = ps1_bios_choice(config_in_game());
	boot_bios.choice = (unsigned)choice;
	if (choice != BB_BIOS_BUILTIN) {
#if defined(__3DS__) || defined(BB_TEST_BIOS_LOAD)
		bb_loading_report(330,360,750,false);
		bb_later_task task = { .fn = scan_catalog };
		bb_later_do_first(&task);
		while (!bb_later_done(&task)) {
			bb_loading_tick(false);
#ifdef __3DS__
			svcSleepThread(10000000LL); /* yield even during HOME or loss of GPU rights */
#endif
		}
#else
		boot_bios.incomplete = !bb_bios_prepare_launch(BB_BIOS_PS1, choice);
#endif
		for (unsigned region = 0; region <= BB_BIOS_REGION_EU; region++) {
			const bb_bios_entry *file = bb_bios_resolve(BB_BIOS_PS1, choice, region);
			boot_bios.initial[region] = file;
			boot_bios.alternate[region] = bb_bios_resolve_other(BB_BIOS_PS1, choice, region, file);
		}
	}
	boot_bios.pending = true;
}

/* The run adapter enables this one load after the save owner is known. The
 * later settings edit/owner re-open and every reset leave the catalogue alone. */
BB_MENU_CODE void __wrap_gamecfg_load(const char *name)
{
	__real_gamecfg_load(name);
	if (boot_bios.prepare) prepare_launch();
}
