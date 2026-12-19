#ifndef BREADBOX_GBA_CART_H
#define BREADBOX_GBA_CART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bb_paths.h"
#include "gba_system_id.h"

#define GBA_CART_MAX_BYTES (32u * 1024u * 1024u)
/* The header distinguishes oversized bank-switched cartridges from ordinary
 * dumps with bytes beyond the addressable ROM window. */
static inline bool gba_cart_needs_banks(uint64_t size, const unsigned char header[192])
{ return size > GBA_CART_MAX_BYTES && header[0xac] == 'M'; }

static inline uint32_t gba_cart_mapped_bytes(uint64_t size)
{ return size > GBA_CART_MAX_BYTES ? GBA_CART_MAX_BYTES : (uint32_t)size; }

#define GBA_CART_CACHE_DIR BBP_ROM_CACHE_SYSTEM("gba")   /* host tests list this folder */
#define GBA_CART_CACHE_MAX_BYTES GBA_CART_MAX_BYTES

typedef enum {
    GBA_CART_OK = 0,
    GBA_CART_INVALID,
    GBA_CART_IO_ERROR,
    GBA_CART_MULTI_ROM,
    GBA_CART_TOO_LARGE,
    GBA_CART_UNSUPPORTED,
    GBA_CART_ARCHIVE_TOO_LARGE,
    GBA_CART_CORRUPT
} gba_cart_result;

bool gba_cart_is_path(const char *path);
/* A loose-header file: listed only by mGBA's looser rule (a ROM hack, issue #9). It adopts no old save, is asked and
 * marks nothing (gba_cart.c). */
bool gba_cart_loose_header(const unsigned char header[192]);
#define GBA_DIGEST_BYTES 32
/* The old CRCs are lookup hints for legacy progress only. */
typedef struct gba_cart_id {
    unsigned char digest[GBA_DIGEST_BYTES], header[192];
    uint32_t crc, sample, size;
} gba_cart_id;
bool gba_cart_identify(const char *path, gba_cart_id *id);
/* Menu thread only. 1 verified, 0 unreadable, -1 Back. */
int gba_cart_menu_check(const char *path, gba_cart_id *id, bool launch);
bool gba_cart_identify_cancel(const char *path,gba_cart_id *id,bool (*cancel)(void *),void *arg);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Fast owner verification for an existing .rom-owner record: checks mapped size, 192-byte header,
 * and the 5-window legacy sample (~20 KiB read total instead of hashing the entire ROM). */
bool gba_cart_sample_matches(const char *path,const gba_cart_id *expected);
void *gba_cart_import_zip(const char *path, uint64_t *size);
#endif
/* Both cache checks are sampled hints. Only the full hash taken while
 * staging the cartridge can select the writable save at launch. */
bool gba_cart_cached(const char *path, gba_cart_id *id);
bool gba_cart_cached_for_launch(const char *path, gba_cart_id *id);
void gba_cart_remember(const char *path, const gba_cart_id *id);
void gba_cart_remember_archive(const char *path,const char *extract,const gba_cart_id *id);
/* A launch: keep the hint in memory and write it after the game (gba_cart_hint_flush, from the menu's work after
 * the shelf returns). extract: the ZIP's extracted copy, NULL for a raw file. */
void gba_cart_remember_later(const char *path, const char *extract, const gba_cart_id *id);
void gba_cart_hint_flush(void);
bool gba_cart_identify_peer(const char *path, gba_cart_id *id);
bool gba_cart_identify_peer_cancel(const char *path, gba_cart_id *id, bool (*cancel)(void *), void *arg);
typedef struct gba_cart_hash gba_cart_hash;
gba_cart_hash *gba_cart_hash_start(uint32_t size);
bool gba_cart_hash_add(gba_cart_hash *, const void *bytes, size_t count);
/* Returns false for a partial image or invalid header. Always frees the hash. */
bool gba_cart_hash_finish(gba_cart_hash *, gba_cart_id *);
/* Legacy callers that need the actual full CRC (never the sampled alias). */
bool gba_cart_fingerprint(const char *path, unsigned char header[192], uint32_t *crc);
bool gba_cart_index_fingerprint(const char *path, unsigned char header[192], uint32_t *crc);
bool gba_cart_header(const char *path, unsigned char header[192]);
/* Include recognizable oversized ZIPs so selecting one can explain the limit. */
bool gba_cart_catalog_header(const char *path, unsigned char header[192]);
/* ZIPs are fully streamed and CRC checked. Direct paths are returned unchanged. */
gba_cart_result gba_cart_prepare(const char *path, const char **rom_path);
gba_cart_result gba_cart_prepare_progress(const char *path, const char **rom_path, bool (*progress)(unsigned bytes, unsigned total));
/* A hit supplies a preparation hint. For a ZIP, compare the staged
 * bytes against the archive digest on both hits and misses. */
gba_cart_result gba_cart_prepare_verified(const char *path,const char **rom_path,gba_cart_id *expected,
                                         bool *hit,bool (*progress)(unsigned,unsigned));
void gba_cart_forget_extraction(const char *path);
/* True for an oversized bank-switched cartridge. */
bool gba_cart_too_large(const char *path);
const char *gba_cart_error(gba_cart_result result);
/* gpSP's save type after loading a cartridge (gba_memory.h BACKUP_*, FLASH_SIZE_*). */
enum { GBA_SAVE_SRAM, GBA_SAVE_FLASH, GBA_SAVE_EEPROM, GBA_SAVE_UNKNOWN };
enum { GBA_FLASH_64K = 1, GBA_FLASH_128K = 2 };
/* A save file of this many bytes could be the cartridge's own chip as other emulators write it:
 * EEPROM 512 B or 8 KiB, SRAM 32 KiB, 64K flash 64 KiB; any of those when the type is unknown;
 * none for 128K flash. Only adds "Use it" to the damaged-save question (bb_save_ops.battery_native);
 * the size alone never proves where the file came from or the EEPROM's capacity. */
static inline bool gba_cart_save_fits(uint32_t type, uint32_t flash_banks, size_t bytes)
{
    bool eeprom = bytes == 512 || bytes == 8192, sram = bytes == 32768, flash = bytes == 65536;
    if (type == GBA_SAVE_EEPROM) return eeprom;
    if (type == GBA_SAVE_SRAM) return sram;
    if (flash_banks == GBA_FLASH_128K) return false;
    if (type == GBA_SAVE_FLASH) return flash;
    return eeprom || sram || flash;
}

#endif
