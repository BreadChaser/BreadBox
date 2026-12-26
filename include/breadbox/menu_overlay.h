/* Menu overlay runtime ABI and synchronous call entry points.
 * Built on top of the minimal fixed-VA loader core (fixed_loader.h) so this
 * layer can move into the boot-loaded resident module unchanged. GPL-2.0-or-later. */
#ifndef BB_MENU_OVERLAY_H
#define BB_MENU_OVERLAY_H
#include "fixed_loader.h"

typedef struct {
 uint32_t abi;
 uint32_t size;
 const void *table;
} bb_overlay_imports;

typedef unsigned (*bb_overlay_entry)(const bb_overlay_imports *imports, void *arg);

static inline bb_overlay_status bb_overlay_check_header(const bb_overlay_header *header, size_t bytes,
                                                        uint32_t base, size_t slot_limit, uint32_t tag,
                                                        uint32_t abi, uint32_t import_bytes,
                                                        const uint8_t *app_id)
{
 const bb_fixed_image_spec spec = {base, slot_limit, tag, abi, import_bytes, app_id, 0u};
 return bb_fixed_check_header(header, bytes, &spec);
}

/* Synchronous menu-overlay reader/runner (app/ui/menu_overlay_run.c; moves into resident module). */
bb_overlay_status bb_overlay_read(bb_blob_read_fn read_image, void *context, size_t bytes,
                                  void *arena, uint32_t base, size_t slot_bytes,
                                  uint32_t tag, uint32_t abi, uint32_t import_bytes,
                                  const uint8_t *app_id, bb_overlay_header *header_out);

void bb_overlay_clear(void *arena, size_t bytes);

typedef struct {
 void *(*commit)(void *context, size_t slot_bytes);
 bool (*protect)(void *context, void *memory, size_t code_bytes);
 bool (*publish)(void *context, void *memory, size_t code_bytes);
 bool (*release)(void *context, void *memory, size_t slot_bytes);
} bb_overlay_slot_ops;

/* Execute one sealed overlay synchronously inside an isolated transient slot. */
bb_overlay_status bb_overlay_run(const bb_overlay_slot_ops *slot, void *slot_context,
                                 bb_blob_read_fn read_image, void *read_context,
                                 size_t bytes, size_t slot_bytes, uint32_t base,
                                 uint32_t tag, const uint8_t *app_id,
                                 const bb_overlay_imports *imports, void *arg,
                                 unsigned *result);

/* Menu overlay runtime entry points (implemented in platform/3ds/bb_menu_overlay.c). */
bb_overlay_status bb_menu_overlay_call(const char *name, uint32_t tag,
                                       const bb_overlay_imports *imports,
                                       void *arg, unsigned *result);
bool bb_menu_overlay_available(void);

#if !defined(__3DS__) || defined(BB_MENU_OVERLAY_TEST)
typedef struct {
 bool (*snapshot)(void *context, uint32_t *arena_crc, uint32_t *jit_crc,
                  uint32_t *state_crc, size_t *state_bytes);
 void *context;
} bb_overlay_paused_probe;

typedef struct {
 bb_overlay_status status;
 unsigned value;
 bool snapshot_ok;
 bool arena_unchanged;
 bool jit_unchanged;
 bool state_unchanged;
 size_t state_bytes;
} bb_overlay_paused_result;

bool bb_overlay_paused_run(const bb_overlay_slot_ops *slot, void *slot_context,
                           bb_blob_read_fn read_image, void *read_context,
                           size_t bytes, size_t slot_bytes, uint32_t base,
                           uint32_t tag, const uint8_t *app_id,
                           const bb_overlay_imports *imports, void *arg,
                           const bb_overlay_paused_probe *probe,
                           bb_overlay_paused_result *out);
#endif
#endif
