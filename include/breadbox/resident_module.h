/* Boot-loaded persistent resident module ABI (fixed VA 0x0d100000, never freed).
 * App calls into the module strictly through bb_resident_exports; module statics
 * are private to the module and reached only through typed accessors.
 * Per-feature export tables are composed from modules/resident/parts/ by
 * tools/build/menu-overlay.py (gen-resident).
 * GPL-2.0-or-later. */
#ifndef BB_RESIDENT_MODULE_H
#define BB_RESIDENT_MODULE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "menu_overlay.h"
#include "bb_room2_cheat_io.h"
#include "bb_save.h"
#include "history.h"

enum {
 BB_RESIDENT_MODULE_ABI = 1u,
 BB_RESIDENT_FLAG_ALLOW_EMU_OVERLAYS = 1u << 0,
 BB_RESIDENT_SELFTEST_PENDING = 1u,
 BB_RESIDENT_SELFTEST_PASSED = 2u,
};

/* Typed host -> resident-module import table (zero direct app symbol links). */
typedef struct {
 uint32_t abi;
 uint32_t size;
 const uint8_t *app_id;
 uintptr_t write_data_to_stack;
 bool (*loader_quarantined)(void);
 void (*loader_quarantine)(void);
 bool (*loader_in_emulator)(void);
 bool (*has_svchax)(void);
 void *(*slot_commit)(uint32_t base, size_t span);
 bool (*slot_publish)(uint32_t base, size_t code_bytes);
 bool (*slot_release)(uint32_t base, size_t span);
 bb_overlay_status (*image_load_path)(const char *path, const bb_fixed_image_spec *spec,
                                      bb_fixed_loaded *out);
 int (*query_memory)(uint32_t addr, uint32_t *base, uint32_t *size,
                     uint32_t *state, uint32_t *perm);
 void *(*alloc)(size_t bytes);
 void *(*realloc_fn)(void *ptr, size_t bytes);
 void (*dealloc)(void *ptr);
 int (*format)(char *dst, size_t cap, const char *fmt, ...);
 void (*log_line)(const char *line);
 void *(*tls_ptr)(void);
 void (*set_exception_handler)(void *handler, void *stack_top, uintptr_t data);
 float (*cosf_fn)(float x);
 float (*sinf_fn)(float x);
 float (*expf_fn)(float x);
 uint32_t flags;
 const bb_room2_cheat_io *room2_cheat_io;
 void *(*pin_safe_load)(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info);
 bool (*pin_history_add)(const char *key, hist_kind_t kind, const char *ext, const void *data, size_t n);
 bool (*pin_history_has_pin)(const char *key, const void *data, size_t n);
 bool (*pin_save_flush)(void);
 uint32_t (*pin_durable_crc)(void);
 const bb_save_ops *(*pin_session_ops)(void);
 void (*pin_set_session_ops)(const bb_save_ops *ops);
} bb_resident_imports;

#ifdef __arm__
_Static_assert(sizeof(bb_resident_imports) == 128u, "ARM32 resident import table size");
#endif

#include "resident_parts_types.h"

/* Typed resident-module -> app export table (function pointers & const sub-tables only). */
typedef struct {
 uint32_t abi;
 uint32_t size;
 bool (*menu_overlay_available)(void);
 bb_overlay_status (*menu_overlay_call)(const char *name, uint32_t tag,
                                        const bb_overlay_imports *imports,
                                        void *arg, unsigned *result);
 unsigned (*selftest_state)(void);
 bool (*ensure_ready)(bool *ran_selftest);
#include "resident_parts_exports.h"
} bb_resident_exports;

static inline bool bb_resident_data_in_range(const void *ptr, size_t bytes,
                                             uint32_t base, size_t slot_bytes)
{
 if(!ptr)
  return false;
 if(!base)
  return true;
 uint32_t lo = base + (uint32_t)sizeof(bb_overlay_header);
 uint32_t hi = base + (uint32_t)slot_bytes;
 uint32_t addr = (uint32_t)(uintptr_t)ptr;
 return addr >= lo && addr <= hi && bytes <= (size_t)(hi - addr);
}

/* Validate an export table returned by the resident module entry point. */
static inline bool bb_resident_exports_valid(const bb_resident_exports *exp,
                                             uint32_t base, size_t code_bytes,
                                             size_t slot_bytes)
{
 if(!exp || exp->abi != BB_RESIDENT_MODULE_ABI || exp->size != sizeof(*exp))
  return false;
 if(
#include "resident_parts_valid_tables.h"
 )
  return false;
 const uint32_t lo = base + (uint32_t)sizeof(bb_overlay_header);
 const uint32_t hi = base + (uint32_t)code_bytes;
 const uintptr_t fns[] = {
  (uintptr_t)exp->menu_overlay_available,
  (uintptr_t)exp->menu_overlay_call,
  (uintptr_t)exp->selftest_state,
  (uintptr_t)exp->ensure_ready,
#include "resident_parts_valid_fns.h"
 };
 for(size_t i = 0; i < sizeof(fns) / sizeof(fns[0]); i++) {
  if(!fns[i])
   return false;
  if(base && !bb_core_blob_code((uint32_t)fns[i], lo, hi))
   return false;
 }
 return true;
}

/* Boot-time loader entry points (platform/3ds/bb_menu_overlay.c). */
bool bb_resident_module_boot(void);
void bb_resident_module_log_boot(void);
unsigned bb_resident_selftest_state(void);
const bb_resident_exports *bb_resident_exports_get(void);

#endif
