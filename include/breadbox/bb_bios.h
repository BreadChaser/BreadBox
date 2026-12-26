#ifndef BB_BIOS_H
#define BB_BIOS_H
/* The player's BIOS files, known by content: what is in the BIOS folder, named by checksum, remembered between
 * launches (config/firmware-index), and the per-system / per-game choice resolved against it (app/services/bb_bios.c).
 * The app ships no BIOS; the built-in ones need no file. */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef enum { BB_BIOS_PS1, BB_BIOS_GBA, BB_BIOS_SYSTEMS } bb_bios_system;
/* The stored choice: these two, or a file's CRC-32 as an int (never a name or a list position). */
enum { BB_BIOS_AUTOMATIC = 0, BB_BIOS_BUILTIN = 1 };
enum { BB_BIOS_REGION_US, BB_BIOS_REGION_JP, BB_BIOS_REGION_EU };   /* the PlayStation core's own order */
#define BB_BIOS_NAME_LEN 44
/* Besides the BIOS folder itself, each system has a folder one level down that holds only its files. */
#define BB_BIOS_PS1_DIR "ps1/"
#define BB_BIOS_GBA_DIR "gba/"
typedef struct {
	char file[64];             /* path under the BIOS folder: a file name, or "ps1/<name>" (one level down, never "..") */
	char name[BB_BIOS_NAME_LEN];   /* what the player reads: "SCPH-1001 (USA, 2.2)" */
	uint32_t crc;
	uint8_t region;            /* BB_BIOS_REGION_* (PlayStation) */
} bb_bios_entry;

/* Make the catalogue current: reads the remembered index, lists the folder (names, sizes, dates; no file is opened
 * unless it is new or changed) and rewrites the index when something changed. The catalog stays in memory for
 * subsequent launches. */
void bb_bios_refresh(void);
void bb_bios_settings_begin(void);   /* load cached labels; scan only when the BIOS selector is used */
void bb_bios_forget(void);
#ifndef __3DS__
bool bb_bios_loaded(void);
const char *bb_bios_folder(void);
void bb_bios_set_paths(const char *folder, const char *index_file);
unsigned bb_bios_count(bb_bios_system system);
const bb_bios_entry *bb_bios_at(bb_bios_system system, unsigned index);
unsigned bb_bios_card_reads(void);   /* files opened for reading since start (tests: a launch adds none) */
#endif

/* Rows: the label of a stored value ("Automatic", "Built-in", a file's name, "Missing file"), and the next value in
 * the row's list (Automatic, Built-in, then each file) in a direction. */
const char *bb_bios_row_label(bb_bios_system system, int value);
const char *bb_bios_label(bb_bios_system system, int value);
#include "bb_settings.h"
enum { BB_BIOS_LIST_MAX = 128 };
void bb_bios_choices(bb_bios_system system, int value, bb_setting_list *list);
int bb_bios_step(bb_bios_system system, int value, int direction);
extern const char bb_bios_continue_hint[];
/* Text form kept in the PlayStation's option files: "auto", "HLE" (the core's own word for built-in), 8 hex digits. */
bool bb_bios_from_text(const char *text, int *value);
const char *bb_bios_to_text(int value, char out[9]);

/* File to load, or NULL for built-in. A missing explicit choice uses the Automatic file, which has a different
 * checksum. Automatic takes the first file in the disc's region, then tries the other regions in core order. */
const bb_bios_entry *bb_bios_resolve(bb_bios_system system, int value, unsigned region);
/* Alternate candidate from the same snapshot. Recheck a changed entry on the next refresh. */
const bb_bios_entry *bb_bios_resolve_other(bb_bios_system system, int value, unsigned region,
                                          const bb_bios_entry *exclude);
void bb_bios_recheck_file(uint32_t crc);
/* False when enumeration was incomplete; known choices may still be usable. */
bool bb_bios_prepare_launch(bb_bios_system system, int value);
void bb_bios_validate_gba(const char *name);   /* refresh the one launch filename after loading the index */

/* Format and Automatic preference owned by the respective system adapters. */
#define BB_BIOS_HEAD 512u
#define BB_BIOS_TAIL 256u
unsigned bb_ps1_bios_image_size(const char *name, uint32_t size);
unsigned bb_gba_bios_image_size(const char *name, uint32_t size);
int bb_ps1_bios_preference(const char *name);
bool bb_gba_bios_retail(uint32_t crc);
bool bb_bios_classify_gba(const uint8_t *head, size_t head_len, uint32_t crc, bb_bios_entry *out);

/* Name PlayStation contents without card access. */
bool bb_bios_classify_ps1(const uint8_t *head, size_t head_len, const uint8_t *tail, size_t tail_len, uint32_t crc,
                          bb_bios_entry *out);
#endif
