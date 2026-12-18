/* The real 0.9.5 save-name lookup for the PlayStation folder tests: systems/ps1/saveid.c compiled as it is
 * (ps1_saveid_side.c), with a stand-in library (library.c's public view). A game's folder is the one its save name
 * gives, so the tests ask saveid for the name instead of restating its rules. */
#ifndef PS1_REAL_SAVEID_H
#define PS1_REAL_SAVEID_H
#include <stdbool.h>
#include <stddef.h>

void fake_library_clear(void);
/* A library game: its cover key (the 0.9.5 save name's base) and its rows' disc files in order. */
void fake_library_add(const char *cover_key, const char *const *discs, int n);
/* saveid_begin and saveid_confirm, as a launch makes them: the save name of path started from the library (base: the
 * cover key) or the folder browser (base NULL). false: refused. */
bool real_save_name(const char *path, const char *base, const char *serial, char *name, size_t cap);
/* saveid_begin alone (the name before loading). false: refused, or provisional (decided only after loading). */
bool real_begin_name(const char *path, const char *base, char *name, size_t cap);
#endif
