/* Compare with path builders and path expressions from the reference implementation.
 * The backup rows are captured from its live save and history services. */
#include <stdio.h>
#include <string.h>
#include "bb_paths.h"
#include "app_paths.h"
#include "../../systems/gba/gba_paths.h"
#include "../../systems/gb/gb_paths.h"
#include "../../systems/ps1/ps1_paths.h"

#define P(label, ...) do { char b_[1024]; snprintf(b_, sizeof b_, __VA_ARGS__); printf("%s\t%s\n", label, b_); } while (0)
#define K(label, kind, g, n, arg) do { char b_[1024]; int r_ = bbp_path(b_, sizeof b_, kind, g, n, arg); \
	if (r_ >= (int)sizeof b_) return 3;\
	printf("%s\t%s\n", label, b_); } while (0)

static int ps1_game(const char *tag, const char *name)
{
	char l[96];
	const bbp_game *g = BBP_LOOSE(name);
#define L(s) (snprintf(l, sizeof l, "%s.%s", tag, s), l)
	K(L("battery"), BBP_BATTERY, g, 0, NULL);
	K(L("identity"), BBP_IDENTITY, g, 0, ".id");
	for (unsigned s = 0; s < 12; s++) {
		char k[32];
		snprintf(k, sizeof k, "postcard%u", s + 1);
		K(L(k), BBP_POSTCARD, g, s, "");
		snprintf(k, sizeof k, "postcard%u.thm", s + 1);
		K(L(k), BBP_POSTCARD, g, s, ".thm");
	}
	K(L("continue"), BBP_CONTINUE, g, 0, "");
	K(L("continue.thm"), BBP_CONTINUE, g, 0, ".thm");
	{ char b[512]; if (bbp_path(b, sizeof b, BBP_STATE_BASE, g, 0, NULL) >= (int)sizeof b) return 3; printf("%s\t%s\n", L("state-prefix"), b); }
	K(L("settings"), BBP_GAME_SETTINGS, g, 0, NULL);
	K(L("cheats.cht"), BBP_CHEATS, g, 0, ".cht");
	K(L("cheats.txt"), BBP_CHEATS, g, 0, ".txt");
	K(L("cheats.on"), BBP_CHEATS, g, 0, ".on");
	K(L("cheats.codes"), BBP_CHEATS, g, 0, ".codes");
	K(L("backups-dir"), BBP_BACKUP_GROUP, g, 0, NULL);
	P(L("backups-first"), BBP_BACKUPS_DIR "/%s/" BBP_BACKUP_NAME_FMT, name, 1u, "session", 1700000000LL, ".srm");
	K(L("playlog-id"), BBP_PLAYLOG_MARK, g, 0, NULL);
	K(L("recordings"), BBP_RECORDING, g, 0, NULL);
	return 0;
}

/* the names the pinned PlayStation code keeps are the service's text */
_Static_assert(sizeof(PSX3D_SAVE_DIR) == sizeof(BBP_SAVES_DIR) && sizeof(PSX3D_STATE_DIR) == sizeof(BBP_STATES_DIR) &&
	sizeof(PSX3D_CONFIG) == sizeof(BBP_CONFIG_FILE) && sizeof(PSX3D_LOG) == sizeof(BBP_LOG_FILE), "folder names differ");

int main(void)
{
	if (strcmp(PSX3D_SAVE_DIR, BBP_SAVES_DIR) || strcmp(PSX3D_STATE_DIR, BBP_STATES_DIR) || strcmp(PSX3D_CONFIG, BBP_CONFIG_FILE) ||
	    strcmp(PSX3D_LOG, BBP_LOG_FILE) || strcmp(PSX3D_DIR, BBP_ROOT)) return 4;
	P("root", "%s", BBP_ROOT);
	P("dir.parent", "%s", BBP_PARENT_DIR);
	P("file.legacy-config", "%s", BBP_LEGACY_CONFIG_FILE);
	P("file.legacy-config-bak", "%s", BBP_LEGACY_CONFIG_FILE ".bak");
	P("file.legacy-playlog", "%s", BBP_LEGACY_PLAYLOG_FILE);
	P("file.dsp-firmware", "%s", BBP_DSP_FIRMWARE_FILE);
	P("file.doodle", BBP_DOODLE_FMT, BBP_DOODLES_DIR, 0x1a2b3c4dul);
	P("dir.bios", "%s", BBP_BIOS_DIR);
	P("dir.saves", "%s", BBP_SAVES_DIR);
	P("dir.states", "%s", BBP_STATES_DIR);
	P("dir.games", "%s", BBP_GAMES_DIR);
	P("dir.config", "%s", BBP_CONFIG_DIR);
	P("dir.cheats", "%s", BBP_CHEATS_DIR);
	P("dir.backups", "%s", BBP_BACKUPS_DIR);
	P("dir.doodles", "%s", BBP_DOODLES_DIR);
	P("dir.covers", "%s", BBP_COVERS_DIR);
	P("dir.covers.gba", BBP_COVER_SYSTEM_FMT, "gba");
	P("dir.data", "%s", BBP_DATA_DIR);
	P("dir.data.current", "%s", BBP_DATA_CURRENT_DIR);
	P("dir.data.previous", "%s", BBP_DATA_PREVIOUS_DIR);
	P("dir.data.new", "%s", BBP_DATA_NEW_DIR);
	P("dir.data.retired", "%s", BBP_DATA_RETIRED_DIR);
	P("file.data.state", "%s", BBP_DATA_STATE_FILE);
	P("file.data.download", "%s", BBP_DATA_DOWNLOAD_FILE);
	P("dir.logos", "%s", BBP_LOGOS_DIR);
	P("dir.cache", "%s", BBP_CACHE_DIR);
	P("dir.m3u", "%s", BBP_M3U_DIR);
	P("dir.updates", "%s", BBP_UPDATES_DIR);
	P("dir.presets", "%s", BBP_PRESETS_DIR);
	P("dir.gb-system", "%s", BBP_GB_SYSTEM_DIR);
	P("dir.recordings", "%s", BBP_RECORDINGS_DIR);
	P("dir.bench", "%s", BBP_BENCH_DIR);
	P("dir.import-psx3d", "%s", BBP_IMPORT_DIR);
	P("dir.legacy-psx3d", "%s", APP_LEGACY_PSX3D_ROOT);
	P("file.config", "%s", BBP_CONFIG_FILE);
	P("file.games-ini", "%s", BBP_GAMES_INI_FILE);
	P("file.switches", "%s", BBP_SWITCHES_FILE);
	P("file.switches.update.tmp", "%s", BBP_SWITCHES_TMP_FILE);
	P("file.switches.update.bak", "%s", BBP_SWITCHES_BAK_FILE);
	P("file.updates-pref", "%s", BBP_UPDATES_PREF_FILE);
	P("file.board", "%s", BBP_BOARD_FILE);
	P("file.library-index", "%s", BBP_LIBRARY_INDEX_FILE);
	P("file.library-txt", "%s", BBP_LIBRARY_TXT_FILE);
	P("file.last-picture", "%s", BBP_LAST_PICTURE_FILE);
	P("file.playlog", "%s", BBP_PLAYLOG_FILE);
	P("file.favourites", "%s", BBP_FAVOURITES_FILE);
	P("file.log", "%s", BBP_LOG_FILE);
	for (int i = 1; i <= 4; i++) P("file.log.n", BBP_LOG_N_FMT, i);
	P("file.notice", "%s", BBP_NOTICE_FILE);
	P("file.notice.1", "%s.1", BBP_NOTICE_FILE);
	P("file.notice.2", "%s.2", BBP_NOTICE_FILE);
	P("file.notice.stage", "%s.stage", BBP_NOTICE_FILE);
	P("file.shelf-boxes", "%s", BBP_SHELF_BOXES_FILE);
	P("file.shelf-grain", "%s", BBP_SHELF_GRAIN_FILE);
	P("file.covers-state", "%s", BBP_COVERS_STATE_FILE);
	P("file.covers-thumbs", "%s", BBP_COVERS_THUMBS_FILE);
	P("file.covers-download", "%s", BBP_COVERS_DOWNLOAD_FILE);
	P("file.covers-download.2", BBP_COVERS_DOWNLOAD_FMT, 2);
	P("file.covers-pic", "%s/Some Game.png", BBP_COVERS_DIR);
	P("file.covers-gba-pic", "%s/gba/Some Game.png", BBP_COVERS_DIR);
	P("file.logo", BBP_LOGO_FMT, "logoid", ".png");
	P("file.logo.tmp", BBP_LOGO_FMT, "logoid", ".tmp");
	P("file.shelf-pack", BBP_SHELF_PACK_FMT, "gba");
	P("file.spine-logo", BBP_SPINE_LOGO_FMT, "gba", 0x0123456789abcdefULL, ".slg3");
	P("file.spine-logo-legacy", BBP_SPINE_LOGO_FMT, "gba", 0x0123456789abcdefULL, ".slg2");
	P("file.spine-logo-none", BBP_SPINE_LOGO_FMT, "gba", 0x0123456789abcdefULL, ".slg2-none");
	P("file.update.stage", "%s", BBP_UPDATE_STAGE_FILE);
	P("file.update.receipt", "%s", BBP_UPDATE_RECEIPT_FILE);
	P("file.update.status", "%s", BBP_UPDATE_STATUS_FILE);
	P("file.update.accepted", "%s", BBP_UPDATE_ACCEPTED_FILE);
	P("file.update.backoff", "%s", BBP_UPDATE_BACKOFF_FILE);
	P("file.update.phase", "%s", BBP_UPDATE_PHASE_FILE);
	P("file.update.dev-part", "%s", BBP_DEV_UPDATE_FILE);
	P("file.share-cia", "%s", BBP_SHARE_CIA_FILE);
	P("file.touch-side-marker", "%s", BBP_TOUCH_SIDE_MARKER);
	P("file.touch-intro-marker", "%s", BBP_TOUCH_INTRO_MARKER);
	P("file.gba-bios", "%s/" BBP_GBA_BIOS_NAME, BBP_BIOS_DIR);
	P("file.gb-palette", "%s", BBP_GB_PALETTE_FILE);
	P("file.rc5-probe", "%s", BBP_RC5_PROBE_FILE);
	P("file.sd-bench", "%s", BBP_SD_BENCH_FILE);
	P("file.cdtime", "%s", BBP_CDTIME_FILE);
	P("file.vram", "%s", BBP_VRAM_FILE);
	P("file.audio-dspout", "%s/audio_dspout.raw", BBP_DEV_DIR);
	P("file.audio-core", "%s/audio_core.raw", BBP_DEV_DIR);
	P("file.audio-played", "%s/audio_played.raw", BBP_DEV_DIR);
	P("file.bench-txt", "%s", BBP_BENCH_TXT_FILE);
	P("file.bench-tsv", "%s", BBP_BENCH_TSV_FILE);
	P("file.bench-md", "%s", BBP_BENCH_MD_FILE);
	P("file.bench-png", BBP_BENCH_PNG_FMT, "batch", 1);
	P("file.gb3d-skip", "%s/gb3d-skip.txt", BBP_DEV_DIR);
	P("file.lut-shader", "%s/lut-shader.txt", BBP_DEV_DIR);
	P("file.lut-probe", "%s/lut-probe.bin", BBP_DEV_DIR);
	P("file.index-gpu0", "%s/index-gpu0.bin", BBP_DEV_DIR);
	P("file.index-error-gpu", "%s/index-error-gpu.bin", BBP_DEV_DIR);
	P("file.presets-update", "%s/presets-update.txt", BBP_ROOT);
	P("file.presets-new", "%s/presets.new", BBP_ROOT);
	P("file.presets-old", "%s/presets.old", BBP_ROOT);
	P("file.import-finished", "%s", BBP_IMPORT_FINISHED_FILE);
	K("playlog-id.colon", BBP_PLAYLOG_MARK, BBP_LOOSE("gba:x"), 0, NULL);

	if (ps1_game("ps1.single", "Crash Bandicoot") || ps1_game("ps1.multi", "Final Fantasy VII (Disc 1)") ||
	    ps1_game("ps1.clash", "Tekken 3 [SLUS00402]")) return 3;
	P("ps1.multi.m3u", BBP_M3U_FMT, "Final Fantasy VII");
	P("ps1.multi.m3u.hash", BBP_M3U_HASH_FMT, "____", 0x1a2b3c4dul);
	K("ps1.core-card.per-disc", BBP_IDENTITY, BBP_LOOSE("SLUS-00402"), 0, "_1.mcd");
	K("ps1.core-card.shared", BBP_IDENTITY, BBP_LOOSE("pcsx-card1"), 0, ".mcd");

	static const struct { const char *tag, *sys, *key, *skey; } sys[] = {
		{ "gba", "gba", "gb3-0123456789ABCDEFGHJ", NULL },
		{ "gba.zip", "gba", "gb4-0123456789ABCDEFGHK", NULL },
		{ "gb", "gb", "GB3-ABCDEFGHIJKLMNOPQRSTUVWXYZ", "GB-0A1B2C3D" },
		{ "gbc", "gb", "GB3-ZYXWVUTSRQPONMLKJIHGFEDCBA", "GB-FFEE0011" },
		{ "nes", "nes", "NES-01234567", NULL },
	};
	for (unsigned i = 0; i < sizeof sys / sizeof *sys; i++) {
		char l[96];
		const char *t = sys[i].tag;
		const bbp_game *g = BBP_GAME(sys[i].sys, sys[i].key), *sg = BBP_GAME(sys[i].sys, sys[i].skey ? sys[i].skey : sys[i].key);
#define LS(x) (snprintf(l, sizeof l, "%s.%s", t, x), l)
		K(LS("battery"), BBP_BATTERY, g, 0, NULL);
		K(LS("rtc"), BBP_RTC, g, 0, NULL);
		for (unsigned n = 0; n <= 14; n++) {
			char nm[40];
			snprintf(nm, sizeof nm, "state%u", n);
			K(LS(nm), BBP_POSTCARD, g, n, "");
			snprintf(nm, sizeof nm, "state%u.thm", n);
			K(LS(nm), BBP_POSTCARD, g, n, ".thm");
			snprintf(nm, sizeof nm, "state%u.time", n);
			K(LS(nm), BBP_POSTCARD, g, n, ".time");
		}
		K(LS("state-base"), BBP_STATE_BASE, g, 0, NULL);
		K(LS("continue"), BBP_CONTINUE, g, 0, "");
		K(LS("dir.saves"), BBP_FOLDER_SAVES, g, 0, NULL);
		K(LS("dir.states"), BBP_FOLDER_STATES, g, 0, NULL);
		K(LS("dir.games"), BBP_FOLDER_GAMES, g, 0, NULL);
		K(LS("dir.cheats"), BBP_FOLDER_CHEATS, g, 0, NULL);
		K(LS("cheats"), BBP_CHEATS, g, 0, NULL);
		const bbp_game backup = { .system = g->system, .key = g->key, .history_key = i < 2 ? g->key : NULL };
		K(LS("backups-dir"), BBP_BACKUP_GROUP, &backup, 0, NULL);
		K(LS("profile.system"), BBP_PROFILE_SYSTEM, g, 0, "settings");
		K(LS("profile.system.controls"), BBP_PROFILE_SYSTEM, g, 0, "controls");
		K(LS("profile.game"), BBP_PROFILE, sg, 0, "settings");
		K(LS("profile.game.controls"), BBP_PROFILE, sg, 0, "controls");
		P(LS("covers"), BBP_COVER_SYSTEM_FMT "/%s", g->system, "Some Game.png");
	}
	{
		const char *id = "gb3-0123456789ABCDEFGHJ";
		const bbp_game *g = BBP_GAME("gba", id);
		char h[40];
		K("gba.owner", BBP_IDENTITY, g, 0, ".owner");
		snprintf(h, sizeof h, "%016llx", 0x0123456789abcdefULL);
		K("gba.rom-owner", BBP_IDENTITY, BBP_GAME("gba", h), 0, ".rom-owner");
		snprintf(h, sizeof h, "%08lx", 0xdeadbeeful);
		K("gba.legacy-claim", BBP_IDENTITY, BBP_GAME("gba", h), 0, ".legacy-claim");
		K("gba.import-plan", BBP_IDENTITY, g, 0, ".import-plan");
		K("gba.imported", BBP_IDENTITY, g, 0, ".imported");
		K("gba.legacy-id", BBP_IDENTITY, BBP_GAME("gba", "gba-BPEE-12345678"), 0, ".id");
		K("gba.settings.game", BBP_CONFIG_GAME, g, 0, NULL);
		K("gba.settings.system", BBP_CONFIG_SYSTEM, g, 0, NULL);
		K("gba.controls.game", BBP_PROFILE, g, 0, "controls");
		K("gba.controls.system", BBP_PROFILE_SYSTEM, g, 0, "controls");
		K("gba.legacy-folder.saves", BBP_FOLDER_SAVES, g, 0, NULL);
		K("gba.legacy-folder.states", BBP_FOLDER_STATES, g, 0, NULL);
		K("gba.legacy-folder.config", BBP_FOLDER_CONFIG, g, 0, NULL);
		K("gba.legacy-folder.games", BBP_FOLDER_GAMES, g, 0, NULL);
		K("gba.legacy-folder.cheats", BBP_FOLDER_CHEATS, g, 0, NULL);
		K("gba.legacy-state", BBP_POSTCARD, BBP_GAME("gba", "gba-BPEE-12345678"), 3, "");
		snprintf(h, sizeof h, "%016llx", 0x0123456789abcdefULL);
		K("gba.cache.rom", BBP_ROM_CACHE, BBP_GAME("gba", h), 0, ".gba");
		K("gba.cache.rom.meta", BBP_ROM_CACHE, BBP_GAME("gba", h), 0, ".gba.meta");
		K("gba.cache.rom.part", BBP_ROM_CACHE, BBP_GAME("gba", h), 0, ".gba.part");
		P("gba.cache.single-slot", "%s", BBP_OBSOLETE_ROM_FILE);
		K("gba.cache.dir", BBP_ROM_CACHE_DIR, BBP_GAME("gba", ""), 0, NULL);
		K("gba.cache.hint", BBP_ID_CACHE, BBP_GAME("gba", h), 0, ".hint-v2");
		K("gba.cache.crc", BBP_ID_CACHE, BBP_GAME("gba", h), 0, ".crc-fletcher64");
		K("gba.cache.peers", BBP_ID_CACHE, BBP_GAME("gba", "0123456789abcdef"), 0, ".peers-v1");
		K("gba.cache.id-dir", BBP_ID_CACHE_DIR, BBP_GAME("gba", ""), 0, NULL);
	}
	return 0;
}
