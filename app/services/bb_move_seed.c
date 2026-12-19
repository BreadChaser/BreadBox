/* Stage and seal in-game saves for folder moves and cartridge revisions. */
#pragma GCC optimize("Oz")
#include "bb_move_internal.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "bb_folders_shared.h"
#include "bb_slot_store.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#else
/* Host checks that never launch a revision may omit the slot service. */
#pragma weak bb_slot_donor
#endif

/* A released config is text with a complete settings line. In particular a
 * truncated write or a zero-filled file must never displace the live copy. */
char *bbm_config_snapshot(const char *path, uint64_t size, uint32_t crc, uint64_t fnv)
{
	size_t n;
	bool absent;
	char *text = bbm_slurp_bounded(path, 1024 * 1024, &n, &absent);
	bool valid = false;
	if (text && n && n == size && text[n - 1] == '\n' && !memchr(text, 0, n) &&
	    crc32(0, (const unsigned char *)text, (uInt)n) == crc &&
	    bbm_fnv1a64_step(14695981039346656037ull, (const unsigned char *)text, n) == fnv) {
		static const char *const keys[] = {
			"last_dir=", "games_dir=", "last_game=", "theme=", "smooth=",
			"show_fps=", "touch_click_left=", "controller=", "stretch="
		};
		const char *end = text + n;
		for (const char *line = text; line < end && !valid;) {
			const char *nl = memchr(line, '\n', (size_t)(end - line));
			while (line < nl && (*line == ' ' || *line == '\t')) line++;
			for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) {
				size_t len = strlen(keys[i]);
				if ((size_t)(nl - line) > len && !memcmp(line, keys[i], len)) {
					const char *value = line + len;
					while (value < nl && (*value == ' ' || *value == '\t' || *value == '\r')) value++;
					if (value < nl) valid = true;
					break;
				}
			}
			line = nl + 1;
		}
	}
	if (valid) return text;
	free(text);
	return NULL;
}

bool bbm_write_battery_seal_stage(const char *dst_bat, uint64_t sz, uint32_t crc, uint64_t fnv)
{
	char sp[SAFE_PATH_CAP];
	if (!bbm_battery_seal_path(dst_bat, sp)) return true;
	bbp_battery_seal seal;
	bbm_battery_seal_fill(&seal, sz, crc, fnv, sz, crc, fnv);
	return bbm_write_stage_verified(sp, &seal, sizeof seal);
}

/* A battery that came only as its .bak (no primary): the seal names the .bak's bytes, so the folder has its
 * generation evidence like any other. */
bool bbm_seal_backup_only(const char *stage, const char *to_bak, uint64_t size, uint32_t crc, uint64_t fnv)
{
	char primary[SAFE_PATH_CAP];
	size_t n = strlen(to_bak);
	if (n < 5 || n - 4 >= sizeof primary) return false;
	snprintf(primary, sizeof primary, "%.*s", (int)(n - 4), to_bak);
	if (bbm_file_kind(primary + strlen(stage) + 1) != BB_PLAN_BATTERY) return true;
	struct stat st;
	if (!stat(primary, &st)) return true;                   /* the primary came too: its seal stands */
	return errno == ENOENT && bbm_write_battery_seal_stage(primary, size, crc, fnv);
}

static bool seed_file(const bbp_playthrough *slot, const bbp_game *target, bbp_kind kind)
{
	char from[SAFE_PATH_CAP], to[SAFE_PATH_CAP];
	int n = bbp_playthrough_path(from, sizeof from, kind, slot, 0, NULL);
	int k = bbp_path(to, sizeof to, kind, target, 0, NULL);
	if (n < 0 || n >= (int)sizeof from || k < 0 || k >= (int)sizeof to || bbm_has_recovery_for(from, false)) return false;
	struct stat st;
	if (stat(from, &st)) {
		unsigned present;
		if (errno != ENOENT || safe_candidates(from, &present) != SAFE_NAME_ABSENT) return false;
		return kind != BBP_BATTERY || !bbm_battery_seal_path(from, to) || safe_candidates(to, &present) == SAFE_NAME_ABSENT;
	}
	uint32_t crc;
	uint64_t fnv;
	if (!S_ISREG(st.st_mode) || st.st_size <= 0 || !bbm_copy_and_verify(from, to, st.st_size, &crc, &fnv)) return false;
	return kind != BBP_BATTERY || (bbm_battery_seal_check(from, st.st_size, crc, fnv, NULL) == 1 &&
	    bbm_write_battery_seal_stage(to, st.st_size, crc, fnv));
}

/* A settled folder may have a pending slot operation. Use the launch reader, under the source
 * owner's reservation, for the same Active slot and generation that Play would use. */
bool bbm_seed_progress(const bbm_seed *seed, const bbp_game *target)
{
	bbp_game source = seed->source;
	bbp_playthrough slot = {&source, BBP_FIRST_PLAYTHROUGH, 0};
	bbg_game g;
	char name[BBG_SAVE_NAME];
	if (!bbp_route_spec(&g, seed->previous, source.progress_dir ? source.progress_dir : BB_PROGRESS_ROOT "/x")) return false;
	g.lease = bbg_lease_take(g.owner);
	if (!g.lease) return false;
	bool ok = true;
	if (source.progress_dir) {
		g = bbm_slot_managed(&g);
#ifndef BB_RESIDENT_MODULE_BUILD
		ok = bb_slot_donor != NULL;
#endif
		ok = ok && bb_slot_donor(&g, &slot.number, &slot.generation) == BBG_OK;
		if (ok && slot.number) ok = bbg_folder_save_name(source.progress_dir, name) && *name;
		source.save_name = name;
	}
	if (ok && slot.number) ok = seed_file(&slot, target, BBP_BATTERY) && seed_file(&slot, target, BBP_RTC);
	bbg_lease_drop(g.owner, g.lease);
	return ok;
}
#endif
