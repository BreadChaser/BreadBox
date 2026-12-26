/* Minimal fixed-VA sealed image loader core (shared by boot-loaded resident
 * module and transient menu overlays). GPL-2.0-or-later. */
#ifndef BB_FIXED_LOADER_H
#define BB_FIXED_LOADER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "core_blob.h"

enum {
 BB_OVERLAY_MAGIC = 0x4f4d4242u,            /* "BBMO" */
 BB_OVERLAY_FORMAT = 1u,
 BB_OVERLAY_PAGE_BYTES = 4096u,
 BB_OVERLAY_RX_PERM = 5u,                   /* RX: preferred when the kernel allows it */
 BB_OVERLAY_CODE_PERM = 7u,                 /* RWX: fallback when Kernel11 rejects RX */

 /* Transient menu overlay slot: 64 KiB at 0x0d000000..0x0d010000. */
 BB_OVERLAY_BASE = 0x0d000000u,
 BB_OVERLAY_SLOT_BYTES = 64u * 1024u,

 /* Boot-loaded persistent resident module slot at 0x0d100000: up to 256 KiB, or 432 KiB in folder builds (the
  * folder services and the movers live in it: 425,128 B measured on 2026-12-15, 84 B before its next page; the window is a
  * limit, the module's real page-rounded size is what gets committed). Committed at boot from the memory the
  * app leaves outside its heaps, never from the heaps (release-096 FOLDERS-ON-DEFAULT.md has the arithmetic). */
 BB_RESIDENT_MODULE_BASE = 0x0d100000u,
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 BB_RESIDENT_MODULE_MAX_BYTES = 432u * 1024u,
#else
 BB_RESIDENT_MODULE_MAX_BYTES = 256u * 1024u,
#endif

 /* Home menu image slot at 0x0d200000 (1 MiB Home-only window, NEVER loaded during play):
  * loaded at boot and on return from a game, released at game launch together with menu textures.
  * Actual committed pages are page-rounded mem_bytes, not the full window limit. */
 BB_HOME_IMAGE_BASE = 0x0d200000u,
 BB_HOME_IMAGE_MAX_BYTES = 1024u * 1024u,

 /* In-game loadable image slot at 0x0d300000 (hard-capped at 256 KiB):
  * loaded on demand for Pause during play and Settings/Options from Home, released on close.
  * Old 3DS 12 MiB reserve (12,288 KiB) - resident.bbm (432 KiB) = 11,856 KiB free
  * at boot (measured) - PS1 pl_3ds_mmap peak (10,880 KiB) - concurrent transient
  * overlay (64 KiB) = 912 KiB leftover; 256 KiB hard cap keeps 656 KiB margin. */
 BB_INGAME_IMAGE_BASE = 0x0d300000u,
 BB_INGAME_IMAGE_MAX_BYTES = 256u * 1024u,
 BB_FIXED_VA_MAX_BYTES = BB_HOME_IMAGE_MAX_BYTES,
};

_Static_assert(BB_INGAME_IMAGE_MAX_BYTES <= BB_HOME_IMAGE_MAX_BYTES,
               "in-game image cap must fit inside home image slot");

_Static_assert((BB_OVERLAY_BASE & (BB_OVERLAY_PAGE_BYTES - 1u)) == 0, "overlay base page-aligned");
_Static_assert((BB_RESIDENT_MODULE_BASE & (BB_OVERLAY_PAGE_BYTES - 1u)) == 0, "module base page-aligned");
_Static_assert((BB_HOME_IMAGE_BASE & (BB_OVERLAY_PAGE_BYTES - 1u)) == 0, "home image base page-aligned");
_Static_assert((BB_INGAME_IMAGE_BASE & (BB_OVERLAY_PAGE_BYTES - 1u)) == 0, "in-game image base page-aligned");
_Static_assert(BB_OVERLAY_BASE + BB_OVERLAY_SLOT_BYTES <= BB_RESIDENT_MODULE_BASE,
               "resident module VA must not collide with menu overlay slot");
_Static_assert(BB_RESIDENT_MODULE_BASE + BB_RESIDENT_MODULE_MAX_BYTES <= BB_HOME_IMAGE_BASE,
               "home image VA must not collide with resident module slot");
_Static_assert(BB_HOME_IMAGE_BASE + BB_HOME_IMAGE_MAX_BYTES <= BB_INGAME_IMAGE_BASE,
               "in-game image VA must not collide with home image slot");
_Static_assert(BB_INGAME_IMAGE_BASE + BB_INGAME_IMAGE_MAX_BYTES <= 0x0f000000u,
               "in-game image VA must stay well below PS1 mmap downward scan");

typedef enum {
 BB_OVERLAY_TAG_CREDITS = 1u,
 BB_OVERLAY_TAG_FORWARDER = 2u,
 BB_OVERLAY_TAG_FORWARDER_MEDIA = 3u,
 BB_OVERLAY_TAG_CONTROLS = 4u,
 BB_OVERLAY_TAG_RESIDENT = 0x52455331u,     /* "RES1": boot-loaded resident module */
 BB_OVERLAY_TAG_HOME = 0x484f4d31u,         /* "HOM1": Home-only menu image (never loaded during play) */
 BB_OVERLAY_TAG_INGAME = 0x494e4731u,       /* "ING1": in-game loadable image (Settings, later Pause) */
 BB_OVERLAY_TAG_TEST = 0x54535431u,         /* "TST1": host/test refusal tag */
} bb_overlay_tag;

typedef struct {
 uint32_t magic;
 uint32_t format;
 uint32_t flags;
 uint32_t abi;
 uint32_t import_bytes;
 uint32_t tag;
 uint8_t app_id[BB_CORE_BLOB_ID_BYTES];
 uint32_t base;
 uint32_t file_bytes;
 uint32_t mem_bytes;
 uint32_t entry;
 uint32_t text_end;
 uint32_t crc;
} bb_overlay_header;
_Static_assert(sizeof(bb_overlay_header) == 64, "fixed-VA image disk header");

typedef size_t (*bb_blob_read_fn)(void *context, void *dst, size_t bytes);

typedef enum {
 BB_OVERLAY_OK = 0,
 BB_OVERLAY_IO,
 BB_OVERLAY_FORMAT_ERROR,
 BB_OVERLAY_ABI_ERROR,
 BB_OVERLAY_TAG,
 BB_OVERLAY_APP,
 BB_OVERLAY_RANGE,
 BB_OVERLAY_CRC,
 BB_OVERLAY_DEFINES,
 BB_OVERLAY_UNAVAILABLE,
 BB_OVERLAY_QUARANTINED,
 BB_OVERLAY_RELEASE_FAILED,
} bb_overlay_status;

static inline bool bb_overlay_code_perm(unsigned perm)
{
 const unsigned read = 1u, execute = 4u;
 return (perm & (read | execute)) == (read | execute);
}

static inline size_t bb_overlay_align_page(size_t bytes)
{
 return (bytes + (BB_OVERLAY_PAGE_BYTES - 1u)) & ~(size_t)(BB_OVERLAY_PAGE_BYTES - 1u);
}

typedef struct {
 uint32_t base;
 size_t slot_limit;
 uint32_t tag;
 uint32_t abi;
 uint32_t import_bytes;
 const uint8_t *app_id;
 uint32_t defines_hash;   /* 0 for resident/overlays; non-zero SHA-256 prefix for home/in-game images */
} bb_fixed_image_spec;

typedef struct {
 uintptr_t entry;
 size_t slot_bytes;
 size_t code_bytes;
 uint32_t got_defines_hash;
} bb_fixed_loaded;

typedef struct {
 void *(*commit)(void *context, uint32_t base, size_t slot_bytes);
 bool (*publish)(void *context, uint32_t base, size_t code_bytes);
 bool (*release)(void *context, uint32_t base, size_t slot_bytes);
} bb_fixed_slot_ops;

/* Minimal portable fixed-VA validator and loader (app/ui/menu_overlay_image.c). */
bb_overlay_status bb_fixed_check_header(const bb_overlay_header *header, size_t bytes,
                                        const bb_fixed_image_spec *spec);

bb_overlay_status bb_fixed_read_payload(const bb_overlay_header *header,
                                        bb_blob_read_fn read_image, void *context,
                                        size_t bytes, void *arena);

/* Portable peek -> check -> map -> read/CRC -> publish with rollback-release on failure.
 * Leaves the slot mapped on BB_OVERLAY_OK (persistent resident module keeps it;
 * transient menu overlay calls release after its entry returns). */
bb_overlay_status bb_fixed_load_image(const bb_fixed_slot_ops *ops, void *ops_context,
                                      bb_blob_read_fn read_image, void *read_context,
                                      size_t file_bytes, const bb_fixed_image_spec *spec,
                                      bb_fixed_loaded *out);

/* Minimal 3DS fixed-VA primitives (platform/3ds/bb_fixed_loader.c). */
bool bb_fixed_loader_quarantined(void);
void bb_fixed_loader_quarantine(void);
bool bb_fixed_loader_in_emulator(void);
unsigned bb_fixed_last_publish_perm(void);
bool bb_fixed_slot_is_free(uint32_t base, size_t span);
void *bb_fixed_slot_commit(uint32_t base, size_t span);
bool bb_fixed_slot_publish(uint32_t base, size_t code_bytes);
bool bb_fixed_slot_release(uint32_t base, size_t span);
bool bb_fixed_slot_release_poison(uint32_t base, size_t span, bool poison);

/* Load and publish a sealed BBMO image from disk into spec->base (persistent if
 * caller does not release; transient if caller releases after returning). */
bb_overlay_status bb_fixed_image_load_path(const char *path,
                                           const bb_fixed_image_spec *spec,
                                           bb_fixed_loaded *out);
#endif
