/* Boot-loaded persistent resident module (fixed VA 0x0d100000, never freed).
 * First resident content: Layer 2 menu overlay runtime (guarded first-use
 * self-test, slot verification, synchronous overlay call, open/release logging).
 * All module statics are private and exposed only through typed accessors.
 * GPL-2.0-or-later. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "resident_module.h"

#ifndef __arm__
#include <setjmp.h>
#endif

enum {
 MOD_MEMSTATE_FREE = 0u,
 MOD_MEMPERM_EXECUTE = 4u,
 MOD_HANDLER_STACK_BYTES = 4096u,
};

/* Private module statics (live in resident module .data/.bss at 0x0d100000+). */
static unsigned char selftest_state = BB_RESIDENT_SELFTEST_PENDING;
static bb_resident_imports g_imp;
static bool g_ready;

#ifdef __arm__
typedef struct {
 _Alignas(8) uint32_t regs[10]; /* r4-r11, sp, lr */
 uint64_t vfp[8];               /* d8-d15 */
} mod_jmpbuf;

static __attribute__((naked, noinline, target("arm"))) int mod_setjmp(mod_jmpbuf *env)
{
 (void)env;
 __asm__ volatile(
  "stmia r0!, {r4-r11, sp, lr}\n\t"
  "vstmia r0, {d8-d15}\n\t"
  "mov r0, #0\n\t"
  "bx lr\n\t"
 );
}

static __attribute__((naked, noinline, noreturn, target("arm")))
void mod_longjmp(mod_jmpbuf *env, int val)
{
 (void)env;
 (void)val;
 __asm__ volatile(
  "cmp r1, #0\n\t"
  "moveq r1, #1\n\t"
  "ldmia r0!, {r4-r11, sp, lr}\n\t"
  "vldmia r0, {d8-d15}\n\t"
  "mov r0, r1\n\t"
  "bx lr\n\t"
 );
}

static inline void mod_dsb(void)
{
 __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0) : "memory");
}

static inline uint8_t *mod_tls(void)
{
 uint8_t *tls;
 __asm__ volatile("mrc p15, 0, %0, c13, c0, 3" : "=r"(tls));
 return tls;
}

typedef struct {
 mod_jmpbuf env;
 volatile bool caught;
} overlay_guard;

/* Non-returning ARM exception handler: reached only when the stub below faults. */
static __attribute__((target("arm"), noreturn))
void overlay_exception_handler(void *excep, void *regs)
{
 (void)excep;
 (void)regs;
 uint8_t *tls = mod_tls();
 uintptr_t top = *(uint32_t *)(tls + 0x44);
 overlay_guard *volatile *slot = top ? (overlay_guard *volatile *)top : NULL;
 overlay_guard *g = slot ? *slot : NULL;
 if(!g) {
  __asm__ volatile("svc 0x09");
  for(;;) {}
 }
 g->caught = true;
 mod_longjmp(&g->env, 1);
}

/* Calls the published one-word stub under an exception handler of its own, so a slot that cannot run code
 * quarantines the overlays instead of taking the app down. Nothing faults on purpose: a deliberate fault sent
 * through the kernel's exception path took a White down in kernel mode on its first Options (2026-12-11). */
static bool stub_runs(void *memory)
{
 void *handler_stack = g_imp.alloc(MOD_HANDLER_STACK_BYTES + 16u);
 if(!handler_stack)
  return false;
 overlay_guard guard;
 guard.caught = false;
 uint8_t *tls = (uint8_t *)g_imp.tls_ptr();
 uint32_t prev_handler = *(uint32_t *)(tls + 0x40);
 uint32_t prev_stack = *(uint32_t *)(tls + 0x44);
 uint32_t prev_data = *(uint32_t *)(tls + 0x48);
 void *stack_top = (void *)(((uintptr_t)handler_stack + MOD_HANDLER_STACK_BYTES) & ~(uintptr_t)7u);
 overlay_guard *volatile *guard_slot = (overlay_guard *volatile *)stack_top;
 *guard_slot = &guard;
 mod_dsb();
 g_imp.set_exception_handler((void *)(uintptr_t)overlay_exception_handler,
                             stack_top, g_imp.write_data_to_stack);
 volatile bool returned = false;
 if(mod_setjmp(&guard.env) == 0) {
  ((void (*)(void))(uintptr_t)memory)();
  returned = true;
 }
 g_imp.set_exception_handler((void *)(uintptr_t)prev_handler,
                             (void *)(uintptr_t)prev_stack,
                             (uintptr_t)prev_data);
 *guard_slot = NULL;
 mod_dsb();
 g_imp.dealloc(handler_stack);
 return returned && !guard.caught;
}
#else
/* Host builds cannot run ARM code: the test supplies the stub call (tests/menu_overlay/resident_host.c). */
bool mod_host_stub_runs(void *memory);
static bool stub_runs(void *memory) { return mod_host_stub_runs(memory); }
#endif

/* The first transient overlay proves the slot can run code: a page holding one "bx lr", published as an overlay
 * is, called once and released. */
static bool run_first_use_selftest(void)
{
 void *mem = g_imp.slot_commit(BB_OVERLAY_BASE, BB_OVERLAY_PAGE_BYTES);
 if(!mem)
  return false;
 *(volatile uint32_t *)mem = 0xE12FFF1Eu;   /* ARM: bx lr */
 bool published = g_imp.slot_publish(BB_OVERLAY_BASE, BB_OVERLAY_PAGE_BYTES);
 bool returned = published && stub_runs(mem);
 bool released = g_imp.slot_release(BB_OVERLAY_BASE, BB_OVERLAY_PAGE_BYTES);
 return returned && released;
}

static bool slot_freed_nonexec(uint32_t base, size_t span)
{
 uint32_t addr = base;
 const uint32_t limit = base + (uint32_t)span;
 if(limit <= addr)
  return false;
 while(addr < limit) {
  uint32_t rbase = 0, rsize = 0, rstate = 0, rperm = 0;
  if(g_imp.query_memory(addr, &rbase, &rsize, &rstate, &rperm) != 0 || rsize == 0)
   return false;
  if(rstate != MOD_MEMSTATE_FREE || (rperm & MOD_MEMPERM_EXECUTE) != 0)
   return false;
  uint32_t next = rbase + rsize;
  if(next <= addr)
   return false;
  addr = next;
 }
 return true;
}

static bool mod_ensure_ready(bool *ran_selftest)
{
 if(ran_selftest)
  *ran_selftest = false;
 if(!g_ready || g_imp.loader_quarantined())
  return false;
 if(selftest_state == BB_RESIDENT_SELFTEST_PASSED)
  return true;
 if(g_imp.loader_in_emulator()) {
  if(g_imp.flags & BB_RESIDENT_FLAG_ALLOW_EMU_OVERLAYS) {
   selftest_state = BB_RESIDENT_SELFTEST_PASSED;
   return true;
  }
  g_imp.loader_quarantine();
  return false;
 }
 if(!g_imp.has_svchax() || !run_first_use_selftest()) {
  g_imp.loader_quarantine();
  g_imp.log_line("menu overlay: first-use self-test failed; overlays disabled");
  return false;
 }
 selftest_state = BB_RESIDENT_SELFTEST_PASSED;
 if(ran_selftest)
  *ran_selftest = true;
 return true;
}

static bool mod_menu_overlay_available(void)
{
 return g_ready && !g_imp.loader_quarantined();
}

static unsigned mod_selftest_state(void)
{
 return (unsigned)selftest_state;
}

static bb_overlay_status mod_menu_overlay_call(const char *name, uint32_t tag,
                                               const bb_overlay_imports *imports,
                                               void *arg, unsigned *result)
{
 if(!g_ready || !name || !imports || !imports->table || imports->size == 0)
  return BB_OVERLAY_UNAVAILABLE;
 if(g_imp.loader_quarantined())
  return BB_OVERLAY_QUARANTINED;
 bool ran_selftest = false;
 if(!mod_ensure_ready(&ran_selftest))
  return BB_OVERLAY_UNAVAILABLE;

 char path[64];
 g_imp.format(path, sizeof(path), "romfs:/overlays/%s.bbo", name);
 bb_fixed_image_spec spec;
 spec.base = BB_OVERLAY_BASE;
 spec.slot_limit = BB_OVERLAY_SLOT_BYTES;
 spec.tag = tag;
 spec.abi = imports->abi;
 spec.import_bytes = imports->size;
 spec.app_id = g_imp.app_id;

 bb_fixed_loaded loaded;
 loaded.entry = 0;
 loaded.slot_bytes = 0;
 loaded.code_bytes = 0;
 bb_overlay_status status = g_imp.image_load_path(path, &spec, &loaded);
 if(status != BB_OVERLAY_OK) {
  char line[96];
  g_imp.format(line, sizeof(line), "menu overlay: failed name=%s status=%u; overlays disabled",
               name, (unsigned)status);
  g_imp.log_line(line);
  return status;
 }

 unsigned value = ((bb_overlay_entry)loaded.entry)(imports, arg);
 {
  char line[128];
  g_imp.format(line, sizeof(line),
               "menu overlay: open name=%s tag=%u pages=%u selftest=%s result=%u",
               name, (unsigned)tag, (unsigned)(loaded.slot_bytes / BB_OVERLAY_PAGE_BYTES),
               ran_selftest ? "ran" : "cached", value);
  g_imp.log_line(line);
 }
 if(!g_imp.slot_release(BB_OVERLAY_BASE, loaded.slot_bytes)) {
  g_imp.loader_quarantine();
  char line[96];
  g_imp.format(line, sizeof(line), "menu overlay: release failed name=%s; overlays disabled", name);
  g_imp.log_line(line);
  return BB_OVERLAY_RELEASE_FAILED;
 }
 bool nonexec = slot_freed_nonexec(BB_OVERLAY_BASE, loaded.slot_bytes);
 {
  char line[96];
  g_imp.format(line, sizeof(line), "menu overlay: release name=%s slot freed nonexec=%d",
               name, nonexec ? 1 : 0);
  g_imp.log_line(line);
 }
 if(!nonexec) {
  g_imp.loader_quarantine();
  return BB_OVERLAY_RELEASE_FAILED;
 }
 if(result)
  *result = value;
 return BB_OVERLAY_OK;
}

static bool imports_complete(const bb_resident_imports *in)
{
 return in && in->abi == BB_RESIDENT_MODULE_ABI && in->size == sizeof(*in) &&
        in->app_id && in->loader_quarantined && in->loader_quarantine &&
        in->loader_in_emulator && in->has_svchax && in->slot_commit &&
        in->slot_publish && in->slot_release && in->image_load_path &&
        in->query_memory && in->alloc && in->realloc_fn && in->dealloc && in->format &&
        in->log_line && in->tls_ptr && in->set_exception_handler &&
        in->cosf_fn && in->sinf_fn && in->expf_fn &&
        in->room2_cheat_io && in->room2_cheat_io->crc32 &&
        in->pin_safe_load && in->pin_history_add && in->pin_history_has_pin &&
        in->pin_save_flush && in->pin_durable_crc && in->pin_session_ops && in->pin_set_session_ops;
}

const bb_resident_imports *mod_imports(void) { return &g_imp; }
float mod_cosf(float x) { return g_imp.cosf_fn(x); }
float mod_sinf(float x) { return g_imp.sinf_fn(x); }
float mod_expf(float x) { return g_imp.expf_fn(x); }
void *mod_malloc(size_t size) { return g_imp.alloc(size); }
void *mod_calloc(size_t n, size_t size)
{
 if (n && size > (size_t)-1 / n) return NULL;
 size_t total = n * size;
 void *p = g_imp.alloc(total ? total : 1u);
 if (p && total) {
  unsigned char *b = p;
  for (size_t i = 0; i < total; i++) b[i] = 0;
 }
 return p;
}
void *mod_realloc(void *p, size_t size) { return g_imp.realloc_fn(p, size); }
void mod_free(void *p) { g_imp.dealloc(p); }
char *mod_strdup(const char *s)
{
 if (!s) return NULL;
 size_t n = 0;
 while (s[n]) n++;
 char *out = g_imp.alloc(n + 1u);
 if (!out) return NULL;
 for (size_t i = 0; i <= n; i++) out[i] = s[i];
 return out;
}

#include "resident_parts_runtime.h"

unsigned bb_resident_module_entry(const bb_overlay_imports *imports, void *arg)
{
 if(!imports || imports->abi != BB_RESIDENT_MODULE_ABI ||
    imports->size != sizeof(bb_resident_imports) || !imports->table || !arg)
  return 0u;
 const bb_resident_imports *in = imports->table;
 bb_resident_exports *out = arg;
 if(!imports_complete(in) || out->size != sizeof(*out))
  return 0u;

 /* Byte copy without libc memcpy (freestanding -nostdlib image). */
 const unsigned char *src = (const unsigned char *)in;
 unsigned char *dst = (unsigned char *)&g_imp;
 for(size_t i = 0; i < sizeof(g_imp); i++)
  dst[i] = src[i];
 selftest_state = BB_RESIDENT_SELFTEST_PENDING;
 g_ready = true;

 out->abi = BB_RESIDENT_MODULE_ABI;
 out->size = sizeof(*out);
 out->menu_overlay_available = mod_menu_overlay_available;
 out->menu_overlay_call = mod_menu_overlay_call;
 out->selftest_state = mod_selftest_state;
 out->ensure_ready = mod_ensure_ready;
#include "resident_parts_assign.h"
 return 1u;
}
