/* GPL-2.0-or-later. Which GBA BIOS a state was made with (gba_state_bios.c). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* The gpSP loader accepts the standard size and ARM branch at the reset vector. */
enum { GBA_BIOS_SIZE = 16384, GBA_BIOS_RESET_BYTE = 0x18 };
static inline bool gba_bios_header(const uint8_t *data) { return data[0] == GBA_BIOS_RESET_BYTE; }
#ifndef GBA_RETAIL_CRC
#define GBA_RETAIL_CRC 0x81977335u
#endif
typedef enum {
	GBA_STATE_BIOS_LOAD,          /* this session's BIOS */
	GBA_STATE_BIOS_USE_BUILTIN,   /* load, then gba_state_bios_switch to the built-in BIOS */
	GBA_STATE_BIOS_USE_FILE,      /* load, then gba_state_bios_switch to the BIOS file on the SD card */
	GBA_STATE_BIOS_TRANSLATE,     /* made with the retail BIOS, not here: load, then gba_state_bios_switch translates the
	                                 loaded CPU to the built-in BIOS and switches to it */
	GBA_STATE_BIOS_REFUSE,        /* do not load: *why says what happened and what to do */
	GBA_STATE_BIOS_SAME           /* this session's BIOS (LOAD), and the state's extra data is handed back by gba_state_bios_switch */
} gba_state_bios_verdict;
void gba_state_bios_stamp(void *state, size_t len);
gba_state_bios_verdict gba_state_bios_prepare(const void *state, size_t len, const char **why);
/* Consume the preflight, or load a rewind frame stamped with the current firmware. */
gba_state_bios_verdict gba_state_bios_check(const void *state, size_t len, const char **why);
void gba_state_bios_clear(void);
bool gba_state_bios_switch(gba_state_bios_verdict verdict);   /* after a successful load; false: not switched */
void gba_state_bios_session(void);   /* a new game session: the dynarec's caches are new */
void gba_state_bios_request(uint32_t choice);
void gba_state_bios_request_file(const char *file);   /* where the choice's file is, relative to the BIOS folder; NULL: the usual one */
bool gba_state_bios_launch_failed(void);
uint32_t gba_state_bios_file_crc(void);   /* the currently loaded image, or zero for built-in */
const char *gba_state_bios_continue_text(void);
const char *gba_state_bios_brief(void);   /* the BIOS file refusal reasons in one line */
bool gba_state_bios_memory_refusal(const char *reason);
void gba_state_bios_folder(const char *dir);   /* where gba_bios.bin is; host fixtures set it */
