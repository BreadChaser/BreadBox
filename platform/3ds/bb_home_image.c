/* Home-only (0x0d200000, romfs:/modules/home.bbh, 1 MiB) and in-game loadable
 * (0x0d300000, romfs:/modules/ingame.bbp, 256 KiB cap) direct-import image loaders,
 * release, reload, and debug poison. GPL-2.0-or-later. */
#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#include "app_log.h"
#include "bb_memprobe.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "bb_home_defines.h"
#include "cold_code.h"
#include "platform_video.h"
#include "home_image.h"
#include "ingame_image.h"

BB_MENU_OBJECT_TEXT_CONST;

extern const uint8_t bb_core_app_id[];

#if defined(BB_HOME_IMAGE_POISON) && BB_HOME_IMAGE_POISON
#define HOME_POISON_ON true
#else
#define HOME_POISON_ON false
#endif

#if defined(BB_INGAME_KEEP_AT_HOME) && BB_INGAME_KEEP_AT_HOME
#define INGAME_KEEP_ON true
#else
#define INGAME_KEEP_ON false
#endif

_Static_assert(offsetof(bb_home_exports, size) == sizeof(uint32_t), "bb_home_exports.size offset");
_Static_assert(offsetof(bb_ingame_exports, size) == sizeof(uint32_t), "bb_ingame_exports.size offset");

typedef struct {
 size_t slot_bytes;
 size_t code_bytes;
 uint32_t boot_load_us;
 uint32_t boot_perm;
 bool loaded;
} image_slot_state;

/* Both export tables (a block of 924 B) are made on first use and kept: zeroed or poisoned when an image goes, as
 * when they were static. Static, they took most of the few late zeroed bytes the image has left. */
typedef struct { bb_home_exports home; bb_ingame_exports ingame; } export_tables;
static export_tables *tables;
static bool tables_make(void)
{
 if(!tables)
  tables = calloc(1, sizeof(*tables));
 return tables != NULL;
}
static image_slot_state home_slot;
static bb_home_persist *home_persist;
static unsigned home_active_depth;

void bb_home_image_enter(void)
{
 home_active_depth++;
}

void bb_home_image_leave(void)
{
 if(home_active_depth > 0u)
  home_active_depth--;
}

unsigned bb_home_image_active_depth(void)
{
 return home_active_depth;
}
static image_slot_state ingame_slot;
static unsigned ingame_depth;
static uint32_t ingame_generation;
static bool home_log_ready;
extern void bb_ingame_image_on_hard_release(void) __attribute__((weak));
extern void bb_shelf_flush_pending_played(void) __attribute__((weak));

static const char *perm_label(unsigned perm)
{
 return perm == BB_OVERLAY_RX_PERM ? "rx" :
        perm == BB_OVERLAY_CODE_PERM ? "perm7" : "emu-rw";
}

static void home_fail_screen(void)
{
 errorConf err;
 errorInit(&err, ERROR_TEXT, CFG_LANGUAGE_EN);
 errorText(&err, "BreadBox could not load its menu.\n\nPlease reinstall BreadBox.");
 errorDisp(&err);
}

static void poison_bytes(void *ptr, size_t bytes)
{
 if(HOME_POISON_ON) {
  uint32_t *words = (uint32_t *)ptr;
  for(size_t i = 0; i < bytes / sizeof(uint32_t); i++)
   words[i] = BB_HOME_POISON_WORD;
 } else {
  memset(ptr, 0, bytes);
 }
}

typedef bool (*validate_exports_fn)(const void *exp, uint32_t base, size_t code_bytes, size_t slot_bytes);

static bool home_validate_cb(const void *p, uint32_t base, size_t code_bytes, size_t slot_bytes)
{
 const bb_home_exports *exp = (const bb_home_exports *)p;
 bool table_in_slot = exp->import_count > 0u && exp->import_count <= 2048u &&
  bb_home_data_in_slot(exp->import_table, (size_t)exp->import_count * sizeof(void *), base, slot_bytes);
 return table_in_slot && bb_home_exports_valid(exp, base, code_bytes);
}

static bool ingame_validate_cb(const void *p, uint32_t base, size_t code_bytes, size_t slot_bytes)
{
 const bb_ingame_exports *exp = (const bb_ingame_exports *)p;
 bool table_in_slot = exp->import_count > 0u && exp->import_count <= 2048u &&
  bb_home_data_in_slot(exp->import_table, (size_t)exp->import_count * sizeof(void *), base, slot_bytes);
 return table_in_slot && bb_ingame_exports_valid(exp, base, code_bytes);
}

static bool load_direct_image(const char *label, const char *path,
                              uint32_t base, size_t slot_limit, uint32_t tag,
                              uint32_t abi, uint32_t import_bytes,
                              void *out_exp, size_t exp_size,
                              image_slot_state *slot,
                              validate_exports_fn validate)
{
 if(slot->loaded)
  return true;

 const u64 t0 = svcGetSystemTick();
 const bb_fixed_image_spec spec = {
  .base = base,
  .slot_limit = slot_limit,
  .tag = tag,
  .abi = abi,
  .import_bytes = import_bytes,
  .app_id = bb_core_app_id,
  .defines_hash = BB_HOME_DEFINES_HASH,
 };
 bb_fixed_loaded loaded = {0};
 bb_overlay_status status = bb_fixed_image_load_path(path, &spec, &loaded);
 if(status != BB_OVERLAY_OK) {
  if(home_log_ready) {
   if(status == BB_OVERLAY_DEFINES)
    log_printf("%s: define hash mismatch expected=%08lx got=%08lx\n",
               label, (unsigned long)BB_HOME_DEFINES_HASH, (unsigned long)loaded.got_defines_hash);
   else if(status == BB_OVERLAY_RANGE)
    log_printf("%s: size/range rejected (limit=%u B)\n", label, (unsigned)slot_limit);
   else
    log_printf("%s: load failed status=%u\n", label, (unsigned)status);
  }
  return false;
 }

 const bb_home_imports tbl = {
  .abi = abi,
  .size = sizeof(bb_home_imports),
  .flags = HOME_POISON_ON ? 1u : 0u,
 };
 const bb_overlay_imports imp = {
  .abi = abi,
  .size = sizeof(tbl),
  .table = &tbl,
 };
 memset(out_exp, 0, exp_size);
 *(uint32_t *)((unsigned char *)out_exp + sizeof(uint32_t)) = (uint32_t)exp_size; /* .size field */
 unsigned ok = ((bb_overlay_entry)loaded.entry)(&imp, out_exp);
 if(ok != 1u || !validate(out_exp, base, loaded.code_bytes, loaded.slot_bytes)) {
  poison_bytes(out_exp, exp_size);
  bb_fixed_slot_release_poison(base, loaded.slot_bytes, HOME_POISON_ON);
  if(home_log_ready)
   log_printf("%s: invalid exports or NULL import ok=%u\n", label, ok);
  return false;
 }

 const u64 elapsed = svcGetSystemTick() - t0;
 const uint32_t load_us = (uint32_t)((elapsed * 1000000ULL) / (u64)SYSCLOCK_ARM11);
 const unsigned perm = bb_fixed_last_publish_perm() & 0xFFu;

 slot->slot_bytes = loaded.slot_bytes;
 slot->code_bytes = loaded.code_bytes;
 slot->loaded = true;

 if(!home_log_ready) {
  slot->boot_load_us = load_us;
  slot->boot_perm = perm;
 } else {
  log_printf("%s: loaded base=%08x pages=%u code_pages=%u load_us=%lu perm=%s(%u) poison=%d\n",
             label, (unsigned)base,
             (unsigned)(slot->slot_bytes / BB_OVERLAY_PAGE_BYTES),
             (unsigned)(slot->code_bytes / BB_OVERLAY_PAGE_BYTES),
             (unsigned long)load_us, perm_label(perm), perm, HOME_POISON_ON ? 1 : 0);
  bb_mem_probe(label, NULL);
 }
 return true;
}

static void release_direct_image(const char *label, uint32_t base,
                                 void *out_exp, size_t exp_size,
                                 image_slot_state *slot)
{
 if(!slot->loaded)
  return;
 const size_t pages = slot->slot_bytes / BB_OVERLAY_PAGE_BYTES;
 const size_t span = slot->slot_bytes;
 slot->loaded = false;
 slot->slot_bytes = 0;
 slot->code_bytes = 0;
 poison_bytes(out_exp, exp_size);
 bool ok = bb_fixed_slot_release_poison(base, span, HOME_POISON_ON);
 if(home_log_ready)
  log_printf("%s: released base=%08x pages=%u ok=%d poison=%d\n",
             label, (unsigned)base, (unsigned)pages, ok ? 1 : 0, HOME_POISON_ON ? 1 : 0);
}

static void log_boot_slot(const char *label, uint32_t base, const image_slot_state *slot)
{
 if(!slot->loaded)
  return;
 log_printf("%s: boot base=%08x pages=%u code_pages=%u load_us=%lu perm=%s(%u) poison=%d\n",
            label, (unsigned)base,
            (unsigned)(slot->slot_bytes / BB_OVERLAY_PAGE_BYTES),
            (unsigned)(slot->code_bytes / BB_OVERLAY_PAGE_BYTES),
            (unsigned long)slot->boot_load_us, perm_label(slot->boot_perm), (unsigned)slot->boot_perm,
            HOME_POISON_ON ? 1 : 0);
 bb_mem_probe(label, NULL);
}

bool bb_home_image_load(void)
{
 if(!bb_home_image_allowed(bb_session_active())) {
  if(home_log_ready)
   log_printf("home image: refused load during active game session\n");
  return false;
 }
 bool was_loaded = home_slot.loaded;
 if(!tables_make())
  return false;
 if(!load_direct_image("home image", "romfs:/modules/home.bbh",
                       BB_HOME_IMAGE_BASE, BB_HOME_IMAGE_MAX_BYTES,
                       BB_OVERLAY_TAG_HOME, BB_HOME_IMAGE_ABI, BB_HOME_IMAGE_IMPORT_BYTES,
                       &tables->home, sizeof(tables->home), &home_slot, home_validate_cb))
  return false;
 if(!was_loaded && home_persist && home_persist->valid)
  tables->home.restore_persist(home_persist);
 if(bb_shelf_flush_pending_played)
  bb_shelf_flush_pending_played();
 return true;
}

bool bb_home_image_boot(void)
{
 if(bb_home_image_load())
  return true;
 home_fail_screen();
 return false;
}

void bb_home_image_log_boot(void)
{
 home_log_ready = true;
 log_boot_slot("home image", BB_HOME_IMAGE_BASE, &home_slot);
}

void bb_home_image_restore(void)
{
 if(!bb_home_image_should_eager_restore(HOME_POISON_ON)) {
  if(home_log_ready)
   log_printf("home image: deferred reload on menu restore (poison=1)\n");
  return;
 }
 bb_home_image_load();
}

void bb_home_image_release(void)
{
 if(home_slot.loaded) {
  if(!bb_home_image_can_release(home_active_depth)) {
   if(home_log_ready)
    log_printf("home image: refused release while active_depth=%u\n", home_active_depth);
   return;
  }
  if(!home_persist)
   home_persist = calloc(1, sizeof(*home_persist));
  if(home_persist) {
   tables->home.save_persist(home_persist);
   home_persist->valid = 1u;
  }
  tables->home.release_resources();
  uintptr_t pd = (uintptr_t)video_pre_draw & ~(uintptr_t)1u;
  if(pd >= BB_HOME_IMAGE_BASE && pd < BB_HOME_IMAGE_BASE + 0x00200000u) {
   if(home_log_ready)
    log_printf("home image: WARNING cleared stale video_pre_draw=%08lx\n", (unsigned long)pd);
   video_pre_draw = NULL;
  }
  if(!bb_later_idle()) {
   if(home_log_ready)
    log_printf("home image: bb_later busy before unmap; settling\n");
   if(!bb_save_settle_timeout(5ULL * SYSCLOCK_ARM11)) {
    if(home_log_ready)
     log_printf("home image: REFUSED unmap while bb_later is still active\n");
    return;
   }
  }
 }
 release_direct_image("home image", BB_HOME_IMAGE_BASE,
                      tables ? &tables->home : NULL, sizeof(tables->home), &home_slot);
}

bool bb_home_image_loaded(void) { return home_slot.loaded; }
const bb_home_exports *bb_home_image_exports(void) { return home_slot.loaded ? &tables->home : NULL; }

void bb_home_image_set_continue_pixels(void *px, bool fixed)
{
 if(!home_persist)
  home_persist = calloc(1, sizeof(*home_persist));
 if(!home_persist)
  return;
 if(home_slot.loaded && !home_persist->valid)
  tables->home.save_persist(home_persist);
 home_persist->home_continue_pixels = px;
 home_persist->home_continue_pixels_fixed = fixed;
 home_persist->valid = 1u;
 if(home_slot.loaded)
  tables->home.restore_persist(home_persist);
}

bool bb_ingame_image_load(void)
{
 if(!tables_make())
  return false;
 return load_direct_image("ingame image", "romfs:/modules/ingame.bbp",
                          BB_INGAME_IMAGE_BASE, BB_INGAME_IMAGE_MAX_BYTES,
                          BB_OVERLAY_TAG_INGAME, BB_INGAME_IMAGE_ABI, BB_INGAME_IMAGE_IMPORT_BYTES,
                          &tables->ingame, sizeof(tables->ingame), &ingame_slot, ingame_validate_cb);
}

bool bb_ingame_image_boot(void)
{
 if(!INGAME_KEEP_ON)
  return true;
 if(bb_ingame_image_load())
  return true;
 home_fail_screen();
 return false;
}

void bb_ingame_image_log_boot(void)
{
 home_log_ready = true;
 if(INGAME_KEEP_ON)
  log_boot_slot("ingame image", BB_INGAME_IMAGE_BASE, &ingame_slot);
 else
  log_printf("ingame image: on-demand base=%08x max=%u keep_at_home=0 poison=%d\n",
             (unsigned)BB_INGAME_IMAGE_BASE, (unsigned)BB_INGAME_IMAGE_MAX_BYTES, HOME_POISON_ON ? 1 : 0);
}

void bb_ingame_image_restore(void)
{
 if(!bb_ingame_image_should_eager_restore(INGAME_KEEP_ON, HOME_POISON_ON))
  return;
 bb_ingame_image_load();
}

bool bb_ingame_image_acquire(void)
{
 if(!ingame_slot.loaded && !bb_ingame_image_load())
  return false;
 ingame_depth++;
 return true;
}

void bb_ingame_image_release_ref(void)
{
 bool keep_now = INGAME_KEEP_ON && !bb_session_active();
 if(bb_ingame_ref_should_release(&ingame_depth, keep_now))
  bb_ingame_image_release();
}

void bb_ingame_image_release(void)
{
 ingame_depth = 0u;
 ingame_generation++;
 if(bb_ingame_image_on_hard_release)
  bb_ingame_image_on_hard_release();
 release_direct_image("ingame image", BB_INGAME_IMAGE_BASE,
                      tables ? &tables->ingame : NULL, sizeof(tables->ingame), &ingame_slot);
}

bool bb_ingame_image_loaded(void) { return ingame_slot.loaded; }
uint32_t bb_ingame_image_generation(void) { return ingame_generation; }
const bb_ingame_exports *bb_ingame_image_exports(void) { return ingame_slot.loaded ? &tables->ingame : NULL; }
