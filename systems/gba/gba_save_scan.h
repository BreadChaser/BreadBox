#ifndef GBA_SAVE_SCAN_H
#define GBA_SAVE_SCAN_H

#include <stdbool.h>
#include <stdint.h>

enum { BATTERIES, STATES, SETTINGS, PROFILES, CHEATS, GBA_SAVE_FOLDERS };
typedef bool (*gba_save_visit)(const char *name, uint64_t size, void *arg);

/* A launch reads each folder once. An incomplete inventory never supplies a
 * negative answer. The inventory belongs to the thread that starts it. */
void gba_save_scan_begin(void);
void gba_save_scan_end(void);
bool gba_save_scan_active(void);
bool gba_save_scan_visit(unsigned folder, const char *prefix, gba_save_visit visit, void *arg);
bool gba_save_scan_absent(const char *path);
void gba_save_scan_changed(const char *path);
/* The listing opened this folder (one of the five): it exists. False without a complete listing. */
bool gba_save_scan_folder_listed(const char *folder);

#endif
