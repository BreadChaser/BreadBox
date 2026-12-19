/* GPL-2.0-or-later. The app's side of the battery pin (the idea and the comparison image are described in
 * modules/resident/battery_pin.c, where the code lives). On the 3DS that code is in the boot-loaded resident module and this
 * file holds only what must stay in the app:
 *  - the rewind gate's per-step parts (the `rewound` flag, bb_save_rewinding, the capture copy): they run while the game
 *    plays, and are a flag test and a memcpy;
 *  - trampolines with the signatures bb_save.c already calls (so its functions keep their sizes), through the module's
 *    typed table;
 *  - the module's imports for the Backups pin check and the active save ops.
 * On the host (BB_USE_RESIDENT_MODULE off) the module source is included here with direct calls: one source, tested whole. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "bb_save.h"
#include "bb_state_disk.h"
#include "history.h"
#include "safefile.h"
#include "cold_code.h"
BB_MENU_OBJECT;

static volatile bool rewound;   /* a rewind session has begun (until the next capture) */
extern const bb_save_ops *bb_save_session_ops;   /* bb_save.c: the session's save ops (its `ops`) */
uint32_t bb_save_durable_crc(void);   /* bb_save.c: the CRC of the battery on the card, as the writer last made it */

/* Backups holds a pin with exactly these bytes (read back from the SD card). */
bool bb_pin_import_has_pin(const char *key, const void *data, size_t n)
{
	enum { MAX = 1 + HIST_CARD_DAYS + HIST_CARD_PINS };
	hist_entry_t *list = malloc(MAX * sizeof(*list));
	unsigned char *b = malloc(n + 1);
	int count = list && b ? history_list(key, true, list, MAX) : 0;
	bool found = false;
	for (int i = 0; i < count && !found; i++) {
		if (list[i].kind != HIST_CARD_PIN || strcmp(list[i].ext, ".sav") || list[i].size != (long)n)
			continue;
		FILE *f = fopen(list[i].path, "rb");
		found = f && fread(b, 1, n + 1, f) == n && !memcmp(b, data, n);
		if (f)
			fclose(f);
	}
	free(list);
	free(b);
	return found;
}

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"

/* The module's imports: the app's functions with the types the table declares. */
const bb_save_ops *bb_pin_import_session_ops(void) { return bb_save_session_ops; }
void bb_pin_import_set_session_ops(const bb_save_ops *ops) { bb_save_session_ops = ops; }

static const bb_battery_pin_api *pin_api(void)
{
	const bb_resident_exports *e = bb_resident_exports_get();
	return e ? e->battery_guard : NULL;
}

/* bb_save.c calls these in place of memcpy / crc32 / history_add_quiet / safe_load. The module is always there once the
 * app has booted (a boot failure ends the app); without the table they do what the plain calls did. */
void *battery_pin_state_file(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info)
{
	const bb_battery_pin_api *a = pin_api();
	return a ? a->state_file(path, fmt, skip, info) : safe_load(path, fmt, skip, info);
}
void *battery_pin_image_adopt(void *dst, const void *card_save, size_t n)
{
	const bb_battery_pin_api *a = pin_api();
	return a ? a->image_adopt(dst, card_save, n) : memcpy(dst, card_save, n);
}
void *battery_pin_image_copy(void *dst, const void *src, size_t n)
{
	const bb_battery_pin_api *a = pin_api();
	return a ? a->image_copy(dst, src, n) : memcpy(dst, src, n);
}
uint32_t battery_pin_crc(uint32_t seed, const void *data, size_t n)
{
	const bb_battery_pin_api *a = pin_api();
	rewound = false;
	return a ? a->crc(seed, data, n) : (uint32_t)crc32(seed, data, (uInt)n);
}
bool battery_pin_history_add(const char *key, hist_kind_t kind, const char *ext, const void *data, size_t n)
{
	const bb_battery_pin_api *a = pin_api();
	return a ? a->history_add(key, kind, ext, data, n) : history_add_quiet(key, kind, ext, data, n);
}
static bool rewind_arm(void)
{
	const bb_battery_pin_api *a = pin_api();
	return a ? a->rewind_arm() : true;
}
#else
#define battery_pin_crc battery_pin_crc_core
#include "../../modules/resident/battery_pin.c"
#undef battery_pin_crc
#define rewind_arm battery_pin_rewind_arm
/* A new session also clears the app-side flag (the 3DS trampoline above does the same). */
uint32_t battery_pin_crc(uint32_t seed, const void *data, size_t n)
{
	rewound = false;
	return battery_pin_crc_core(seed, data, n);
}
#endif

/* A rewind step is about to load an older game (every step asks; this is all that stays in the old text): the first step
 * of each rewind session (a capture ends the session) arms. False: the step must not happen (the notice is the flush's
 * own). */
bool bb_save_rewinding(void)
{
	if (rewound)
		return true;
	rewound = true;
	if (rewind_arm())
		return true;
	rewound = false;
	return false;
}

/* The rewind engine's copy of a captured step (replaces its memcpy): play went on, the next rewind is a new session. */
void *battery_pin_rewind_copy(void *dst, const void *src, size_t n)
{
	rewound = false;
	return memcpy(dst, src, n);
}
