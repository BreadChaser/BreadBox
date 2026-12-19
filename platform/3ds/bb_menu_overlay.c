/* Minimal boot loader and typed-table trampoline for the persistent resident
 * module (0x0d100000, romfs:/modules/resident.bbm, never freed).
 * Layer 2 menu overlay runtime lives inside modules/resident/menu_runtime.c.
 * GPL-2.0-or-later. */
#include <3ds.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>
#include "app_log.h"
#include "cold_code.h"
#include "resident_module.h"

extern const uint8_t bb_core_app_id[];
extern int __ctr_svchax;
extern bool bb_pin_import_has_pin(const char *key, const void *data, size_t n);
extern uint32_t bb_save_durable_crc(void);
extern const bb_save_ops *bb_pin_import_session_ops(void);
extern void bb_pin_import_set_session_ops(const bb_save_ops *ops);
/* Non-zero sentinel keeps these in BB_MENU_DATA (zero BSS / late_bss movement). */
BB_MENU_DATA static bb_resident_exports resident_exports = { .abi = 0xFFFFFFFFu };
BB_MENU_DATA static uint32_t resident_boot_meta = 1u; /* low 16: pages, bits 16..23: perm, bit 24: ok */

PSX3D_COLD static bool res_has_svchax(void)
{
 return __ctr_svchax != 0;
}

PSX3D_COLD static int res_query_memory(uint32_t addr, uint32_t *base, uint32_t *size,
                                       uint32_t *state, uint32_t *perm)
{
 MemInfo info = {0};
 PageInfo page = {0};
 if(R_FAILED(svcQueryMemory(&info, &page, addr)))
  return -1;
 *base = info.base_addr;
 *size = info.size;
 *state = info.state;
 *perm = info.perm;
 return 0;
}

PSX3D_COLD static void res_log_line(const char *line)
{
 if(line) {
  log_printf("%s\n", line);
  log_soon();
 }
}

PSX3D_COLD static void *res_tls_ptr(void)
{
 return getThreadLocalStorage();
}

PSX3D_COLD static void res_set_exception(void *handler, void *stack_top, uintptr_t data)
{
 threadOnException((ExceptionHandler)(uintptr_t)handler, stack_top,
                   (ERRF_ExceptionData *)data);
}

/* Minimal resident failure screen: runs before any folder, log, config, save, or
 * worker starts, so a failed resident-module load writes nothing to the SD card. */
PSX3D_COLD static void resident_fail_screen(bb_overlay_status status)
{
 (void)status;
 errorConf err;
 errorInit(&err, ERROR_TEXT, CFG_LANGUAGE_EN);
 errorText(&err, "BreadBox could not start.\n\nPlease reinstall BreadBox.");
 errorDisp(&err);
}

static int *room2_cheat_errno(void) { return &errno; }
static const bb_room2_cheat_io room2_cheat_io = {
 .error = room2_cheat_errno,
 .fopen = fopen,
 .fread = fread,
 .fseek = fseek,
 .ftell = ftell,
 .fclose = fclose,
 .fgetc = fgetc,
 .fgets = fgets,
 .ferror = ferror,
 .feof = feof,
 .toupper = toupper,
 .fileno = fileno,
 .fstat = fstat,
 .fprintf = fprintf,
 .fputs = fputs,
 .fwrite = fwrite,
 .mkdir = mkdir,
 .strdup = strdup,
 .strncpy = strncpy,
 .strpbrk = strpbrk,
 .remove = remove,
 .bsearch = bsearch,
 .qsort = qsort,
 .snprintf = snprintf,
 .sscanf = sscanf,
 .crc32 = crc32,
 .uncompress = uncompress,
 .bbp_make_folders = bbp_make_folders,
 .bbp_path = bbp_path,
 .safe_begin = safe_begin,
 .safe_finish = safe_finish,
 .safe_recover = safe_recover,
 .safe_text_open = safe_text_open,
 .safe_text_recover_prepare = safe_text_recover_prepare,

#if BB_PROGRESS_PATHS
 .bbp_playthrough_path = bbp_playthrough_path,
#endif
};

PSX3D_COLD bool bb_resident_module_boot(void)
{
 if((resident_boot_meta & (1u << 24)) != 0)
  return true;

 const bb_fixed_image_spec spec = {
  .base = BB_RESIDENT_MODULE_BASE,
  .slot_limit = BB_RESIDENT_MODULE_MAX_BYTES,
  .tag = BB_OVERLAY_TAG_RESIDENT,
  .abi = BB_RESIDENT_MODULE_ABI,
  .import_bytes = sizeof(bb_resident_imports),
  .app_id = bb_core_app_id,
 };
 bb_fixed_loaded loaded = {0};
 bb_overlay_status status = bb_fixed_image_load_path("romfs:/modules/resident.bbm", &spec, &loaded);
 if(status != BB_OVERLAY_OK) {
  resident_fail_screen(status);
  return false;
 }

 static const bb_resident_imports tbl = {
  .abi = BB_RESIDENT_MODULE_ABI,
  .size = sizeof(bb_resident_imports),
  .app_id = bb_core_app_id,
  .write_data_to_stack = (uintptr_t)WRITE_DATA_TO_HANDLER_STACK,
  .loader_quarantined = bb_fixed_loader_quarantined,
  .loader_quarantine = bb_fixed_loader_quarantine,
  .loader_in_emulator = bb_fixed_loader_in_emulator,
  .has_svchax = res_has_svchax,
  .slot_commit = bb_fixed_slot_commit,
  .slot_publish = bb_fixed_slot_publish,
  .slot_release = bb_fixed_slot_release,
  .image_load_path = bb_fixed_image_load_path,
  .query_memory = res_query_memory,
  .alloc = malloc,
  .realloc_fn = realloc,
  .dealloc = free,
  .format = snprintf,
  .log_line = res_log_line,
  .tls_ptr = res_tls_ptr,
  .set_exception_handler = res_set_exception,
  .cosf_fn = cosf,
  .sinf_fn = sinf,
  .expf_fn = expf,
  .room2_cheat_io = &room2_cheat_io,
  .pin_safe_load = safe_load,
  .pin_history_add = history_add_quiet,
  .pin_history_has_pin = bb_pin_import_has_pin,
  .pin_save_flush = bb_save_flush,
  .pin_durable_crc = bb_save_durable_crc,
  .pin_session_ops = bb_pin_import_session_ops,
  .pin_set_session_ops = bb_pin_import_set_session_ops,
#if defined(BB_MENU_OVERLAY_TEST) || defined(BB_UI_FIXTURES)
  .flags = BB_RESIDENT_FLAG_ALLOW_EMU_OVERLAYS,
#else
  .flags = 0u,
#endif
 };
 const bb_overlay_imports imp = {
  .abi = BB_RESIDENT_MODULE_ABI,
  .size = sizeof(tbl),
  .table = &tbl,
 };
 bb_resident_exports exp = { .size = sizeof(exp) };
 unsigned ok = ((bb_overlay_entry)loaded.entry)(&imp, &exp);
 if(ok != 1u || !bb_resident_exports_valid(&exp, BB_RESIDENT_MODULE_BASE, loaded.code_bytes, loaded.slot_bytes)) {
  resident_fail_screen(BB_OVERLAY_ABI_ERROR);
  return false;
 }

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(!bb_folders_bind(exp.folders, BB_RESIDENT_MODULE_BASE,
                                        loaded.code_bytes, loaded.slot_bytes)) {
  resident_fail_screen(BB_OVERLAY_ABI_ERROR);
  return false;
 }
#endif
 resident_exports = exp;
 unsigned pages = (unsigned)(loaded.slot_bytes / BB_OVERLAY_PAGE_BYTES) & 0xFFFFu;
 unsigned perm = bb_fixed_last_publish_perm() & 0xFFu;
 resident_boot_meta = pages | (perm << 16) | (1u << 24);
 return true;
}

PSX3D_COLD void bb_resident_module_log_boot(void)
{
 if((resident_boot_meta & (1u << 24)) == 0)
  return;
 unsigned pages = resident_boot_meta & 0xFFFFu;
 unsigned perm = (resident_boot_meta >> 16) & 0xFFu;
 const char *perm_name = perm == BB_OVERLAY_RX_PERM ? "rx" :
                         perm == BB_OVERLAY_CODE_PERM ? "perm7" : "emu-rw";
 log_printf("resident module: base=%08x pages=%u perm=%s(%u) abi=%u\n",
            (unsigned)BB_RESIDENT_MODULE_BASE, pages, perm_name, perm,
            (unsigned)resident_exports.abi);
}

PSX3D_COLD unsigned bb_resident_selftest_state(void)
{
 if(resident_exports.abi != BB_RESIDENT_MODULE_ABI || !resident_exports.selftest_state)
  return 0u;
 return resident_exports.selftest_state();
}

PSX3D_COLD const bb_resident_exports *bb_resident_exports_get(void)
{
 if(resident_exports.abi != BB_RESIDENT_MODULE_ABI)
  return NULL;
 return &resident_exports;
}

PSX3D_COLD bool bb_menu_overlay_available(void)
{
 if(resident_exports.abi != BB_RESIDENT_MODULE_ABI || !resident_exports.menu_overlay_available)
  return false;
 return resident_exports.menu_overlay_available();
}

PSX3D_COLD bb_overlay_status bb_menu_overlay_call(const char *name, uint32_t tag,
                                                  const bb_overlay_imports *imports,
                                                  void *arg, unsigned *result)
{
 if(resident_exports.abi != BB_RESIDENT_MODULE_ABI || !resident_exports.menu_overlay_call)
  return BB_OVERLAY_UNAVAILABLE;
 return resident_exports.menu_overlay_call(name, tag, imports, arg, result);
}

#ifdef BB_MENU_OVERLAY_TEST
/* Test-only paused-core probe & quarantine hook (completely absent from release builds). */
#include "bb_registry.h"
#include "credits_overlay.h"

extern unsigned char ndrc_bss[];
extern unsigned char __bb_gba_bss_end[];
extern size_t retro_serialize_size(void);
extern bool retro_serialize(void *, size_t);
extern unsigned char psxRegs[0x370];
extern void *gpsp_rom_translation_ptr;
extern void *gpsp_ram_translation_ptr;
extern void *gpsp_rom_translation_cache;
extern void *gpsp_ram_translation_cache;
extern int gpsp_dynarec_enable;
extern uint32_t gpsp_reg[64];

PSX3D_COLD static bool paused_snapshot(void *context, uint32_t *arena_crc, uint32_t *jit_crc,
                                       uint32_t *state_crc, size_t *state_bytes)
{
 const bb_system_t *sys = context;
 size_t arena_len = (uintptr_t)__bb_gba_bss_end > (uintptr_t)ndrc_bss
     ? (size_t)((uintptr_t)__bb_gba_bss_end - (uintptr_t)ndrc_bss) : 0u;
 *arena_crc = bb_core_blob_crc(0, ndrc_bss, arena_len);

 struct {
  uintptr_t rom_ptr, ram_ptr, rom_cache, ram_cache;
  int dynarec;
  u32 arena_base, arena_size, arena_state, arena_perm;
 } jit_meta = {
  .rom_ptr = (uintptr_t)gpsp_rom_translation_ptr,
  .ram_ptr = (uintptr_t)gpsp_ram_translation_ptr,
  .rom_cache = (uintptr_t)gpsp_rom_translation_cache,
  .ram_cache = (uintptr_t)gpsp_ram_translation_cache,
  .dynarec = gpsp_dynarec_enable,
 };
 const u32 arena_page = (u32)(((uintptr_t)ndrc_bss + 4095u) & ~(uintptr_t)4095u);
 MemInfo info = {0};
 PageInfo page = {0};
 if(R_SUCCEEDED(svcQueryMemory(&info, &page, arena_page))) {
  jit_meta.arena_base = info.base_addr;
  jit_meta.arena_size = info.size;
  jit_meta.arena_state = info.state;
  jit_meta.arena_perm = info.perm;
 }
 uint32_t jcrc = bb_core_blob_crc(0, (const unsigned char *)&jit_meta, sizeof(jit_meta));
 jcrc = bb_core_blob_crc(jcrc, (const unsigned char *)gpsp_reg, sizeof(gpsp_reg));
 jcrc = bb_core_blob_crc(jcrc, psxRegs, sizeof(psxRegs));
 *jit_crc = jcrc;

 *state_crc = 0;
 *state_bytes = 0;
 size_t cap = (sys && sys->save && sys->save->state_size) ? sys->save->state_size() : retro_serialize_size();
 void *buf = cap ? calloc(1, cap) : NULL;
 size_t len = cap;
 bool ok = false;
 if(buf) {
  if(sys && sys->save && sys->save->state_save) {
   ok = sys->save->state_save(buf, cap, &len) && len > 0;
  } else {
   ok = retro_serialize(buf, cap);
   if(ok) {
    enum { TRAILER_BYTES = 148u };
    if(cap >= TRAILER_BYTES && memcmp((const unsigned char *)buf + cap - TRAILER_BYTES, "PSX3Dsv1", 8) == 0) {
     uint32_t ver = 0, dlen = 0;
     memcpy(&ver, (const unsigned char *)buf + cap - TRAILER_BYTES + 8u, 4);
     memcpy(&dlen, (const unsigned char *)buf + cap - TRAILER_BYTES + 12u, 4);
     if(ver == 1u && dlen > 0u && dlen <= cap - TRAILER_BYTES)
      len = dlen;
    }
    if(len >= 0x29804du && memcmp((const unsigned char *)buf + 0x298025u, "MISC", 4) == 0)
     memset((unsigned char *)buf + 0x298049u, 0, 4);
   }
  }
 }
 if(ok) {
  *state_crc = bb_core_blob_crc(0, (const unsigned char *)buf, len);
  *state_bytes = len;
 }
 free(buf);
 return ok;
}

static unsigned test_credits_pages;

PSX3D_COLD static bool test_credits_confirm(const char *title, const char *body,
                                            const char *a_label, const char *b_label,
                                            bool destructive)
{
 (void)b_label;
 (void)destructive;
 if(!title || !title[0] || !body || !body[0] || !a_label)
  return false;
 test_credits_pages++;
 return test_credits_pages <= 16u;
}

PSX3D_COLD static void test_credits_navigate(unsigned route) { (void)route; }
PSX3D_COLD static bool test_credits_apt_loop(void) { return true; }
PSX3D_COLD static const char *test_credits_version(void) { return "test"; }

PSX3D_COLD static void *paused_commit(void *ctx, size_t span)
{
 (void)ctx;
 return bb_fixed_slot_commit(BB_OVERLAY_BASE, span);
}

PSX3D_COLD static bool paused_protect(void *ctx, void *mem, size_t code_bytes)
{
 (void)ctx;
 return bb_fixed_slot_publish((uint32_t)(uintptr_t)mem, code_bytes);
}

PSX3D_COLD static bool paused_publish(void *ctx, void *mem, size_t code_bytes)
{
 (void)ctx; (void)mem; (void)code_bytes;
 return true;
}

PSX3D_COLD static bool paused_release(void *ctx, void *mem, size_t span)
{
 (void)ctx;
 return bb_fixed_slot_release((uint32_t)(uintptr_t)mem, span);
}

PSX3D_COLD static size_t paused_read_fd(void *ctx, void *dst, size_t bytes)
{
 int fd = *(const int *)ctx;
 unsigned char *out = dst;
 size_t total = 0;
 while(total < bytes) {
  ssize_t got = read(fd, out + total, bytes - total);
  if(got <= 0)
   break;
  total += (size_t)got;
 }
 return total;
}

PSX3D_COLD static void run_paused_case(const bb_system_t *sys, const char *sys_id,
                                       const char *label, uint32_t tag,
                                       const bb_overlay_imports *imp, void *arg)
{
 static const bb_overlay_slot_ops ops = {
  paused_commit, paused_protect, paused_publish, paused_release
 };
 bb_overlay_paused_probe probe = {paused_snapshot, (void *)sys};
 int fd = open("romfs:/overlays/credits.bbo", O_RDONLY);
 off_t raw_bytes = fd >= 0 ? lseek(fd, 0, SEEK_END) : -1;
 bb_overlay_paused_result res = {.status = BB_OVERLAY_IO};
 bool intact = false;
 if(fd >= 0 && raw_bytes >= (off_t)sizeof(bb_overlay_header) && lseek(fd, 0, SEEK_SET) == 0) {
  size_t slot_bytes = bb_overlay_align_page((size_t)raw_bytes);
  intact = bb_overlay_paused_run(&ops, NULL, paused_read_fd, &fd, (size_t)raw_bytes, slot_bytes,
                                 BB_OVERLAY_BASE, tag, bb_core_app_id, imp, arg, &probe, &res);
 }
 if(fd >= 0)
  close(fd);
 bool slot_free = bb_fixed_slot_is_free(BB_OVERLAY_BASE, BB_OVERLAY_SLOT_BYTES);
 log_printf("menu overlay test paused system=%s case=%s status=%u val=%u pages=%u snapshot=%d arena=%d jit=%d state=%d bytes=%lu intact=%d slot_free=%d\n",
            sys_id, label, res.status, res.value, test_credits_pages, res.snapshot_ok,
            res.arena_unchanged, res.jit_unchanged, res.state_unchanged,
            (unsigned long)res.state_bytes, intact, slot_free);
}

PSX3D_COLD void bb_menu_overlay_test_paused(void)
{
 const bb_system_t *sys = bb_session_system();
 if(!sys)
  return;
 const char *sys_id = sys->id ? sys->id : "unknown";
 bool ran_selftest = false;
 if(resident_exports.abi != BB_RESIDENT_MODULE_ABI || !resident_exports.ensure_ready ||
    !resident_exports.ensure_ready(&ran_selftest)) {
  log_printf("menu overlay test paused system=%s unavailable\n", sys_id);
  return;
 }

 test_credits_pages = 0;
 const bb_credits_imports credits_tbl = {
  .page_navigate = test_credits_navigate,
  .confirm_page = test_credits_confirm,
  .apt_main_loop = test_credits_apt_loop,
  .app_version = test_credits_version,
  .format = snprintf,
 };
 const bb_overlay_imports credits_imp = {
  .abi = BB_CREDITS_OVERLAY_ABI,
  .size = sizeof(credits_tbl),
  .table = &credits_tbl,
 };
 bb_credits_args args = {
  .mode = BB_CREDITS_MODE_CREDITS,
 };
 run_paused_case(sys, sys_id, "entry", BB_OVERLAY_TAG_CREDITS, &credits_imp, &args);

 test_credits_pages = 0;
 run_paused_case(sys, sys_id, "refusal", BB_OVERLAY_TAG_TEST, &credits_imp, &args);
 log_soon();
}
#endif
