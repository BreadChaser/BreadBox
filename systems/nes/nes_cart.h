/* Cartridge sources used by the library and by the QuickNES adapter. GPL-2.0-or-later. */
#ifndef BB_NES_CART_H
#define BB_NES_CART_H
#include "bb_system.h"

bb_probe_result bb_nes_probe(const bb_probe_input *, bb_entry *);
bool bb_nes_identify(const char *, const bb_entry *, bb_content_id *, char *, size_t);
/* Read complete ROM bytes, verify the current launch's save identity and return heap ownership. */
void *bb_nes_read(const bb_launch *, size_t *, bb_content_id *legacy, bb_entry *);
bool bb_nes_cart_read(const char *, bb_content_id *, bb_content_id *, bb_entry *, void **, size_t *, bool (*)(void *), void *);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "nes_progress.h"
bool bb_nes_import_header(const char *path, unsigned char *header);
bool bb_nes_cart_read_owned(const char *, bb_content_id *, bb_content_id *, bb_entry *, void **, size_t *,
                           bb_nes_owner *, bool (*)(void *), void *);
#endif
#endif
