// Which game a save name belongs to (saveid.c)
#pragma once
#include <stdbool.h>
#include <stddef.h>

// saveid.c - which game a save name belongs to (saves/<name>.id)
// Before loading path: the save name to start with. base: the library's name
// for the game (NULL from the folder browser).
void saveid_begin(const char *path, const char *base, char *name, size_t len);
// Card reads only. True for a generated playlist, even if its owner could not be read.
bool saveid_card_begin(const char *path, char *name, size_t len);
// Setup alone may prove the base record and its backup absent from a current listing.
void saveid_plan_begin(const char *path, char *name, size_t len, bool (*absent)(const char *base));
// Before anything of the game is opened (the core, a card, a save, history):
// saveid_begin's reading, kept for the launch's own saveid_begin. false: an
// owner record is there but not complete and valid; the start is refused and
// nothing is written.
bool saveid_preflight(const char *path, const char *base);
// After loading, before any save is read or written: the game's own save name,
// given the serial the core read (CdromId); records it. true when it differs
// from saveid_begin's. *created: a new name was just made for this game.
// A record it needs is unreadable: saveid_unreadable, and name becomes one no
// file can have ("<name> [?]"), so the refused start reads and writes nothing.
bool saveid_confirm(const char *serial, char *name, size_t len, bool *created);
// The ID the core made on its own for a disc whose ID was then corrected for its rules, else "". saveid_confirm goes
// by it instead of the serial it is given: with the corrected one this version and 0.9.6 would choose different names.
extern char saveid_disc_id[10];
// The refused start of saveid_confirm, also for a game folder that could not be checked (folder builds).
void saveid_refuse(char *name, size_t len);
// saveid_begin: the name is another game's (its settings must not apply
// before saveid_confirm); saveid_confirm: the owner record could not be written;
// saveid_unreadable: an owner record is there but could not be read whole, so no
// save may be opened, claimed or written (the start is refused)
extern bool saveid_provisional, saveid_unrecorded, saveid_unreadable;
// The refusal (owner's wording pending): one dialog title and text
extern const char saveid_refusal_title[], saveid_refusal_text[];
