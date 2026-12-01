/* GPL-2.0-or-later. Which GBA BIOS a state was made with (gba_state_bios.c). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
typedef enum {
	GBA_STATE_BIOS_LOAD,          /* this session's BIOS */
	GBA_STATE_BIOS_USE_BUILTIN,   /* load, then gba_state_bios_switch to the built-in BIOS */
	GBA_STATE_BIOS_USE_FILE,      /* load, then gba_state_bios_switch to the BIOS file on the SD card */
	GBA_STATE_BIOS_TRANSLATE,     /* made with the retail BIOS, not here: load, then gba_state_bios_switch translates the
	                                 loaded CPU to the built-in BIOS and switches to it */
	GBA_STATE_BIOS_REFUSE         /* do not load: *why says what happened and what to do */
} gba_state_bios_verdict;
void gba_state_bios_stamp(void *state, size_t len);
gba_state_bios_verdict gba_state_bios_check(const void *state, size_t len, const char **why);
bool gba_state_bios_switch(gba_state_bios_verdict verdict);   /* after a successful load; false: not switched */
void gba_state_bios_session(void);   /* a new game session: the dynarec's caches are new */
const char *gba_state_bios_continue_text(void);
const char *gba_state_bios_brief(void);   /* the refusal reasons in one line */
void gba_state_bios_folder(const char *dir);   /* where gba_bios.bin is (tests; the app's default otherwise) */
