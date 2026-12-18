/* The records the Game Boy Advance writers leave beside a game's battery in saves/gba, named <key><suffix>, which its
 * move leaves behind (bbm_left_behind): the owner record and the import records (gba_saveid.c, gba_legacy.c), and the
 * identity claim 0.9.4 and 0.9.5 wrote (<key>.id, gba_legacy.c basename_claim). One list for the adapter
 * (gba_saveid_folders.inc) and its host test (tests/sd_paths/move.c). */
#pragma once
#define GBA_LEFT_BEHIND ".owner", ".id", ".imported", ".legacy-claim", ".import-plan"
