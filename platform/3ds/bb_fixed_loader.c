/* Minimal 3DS fixed-VA loader core: map, verify, protect, publish, release,
 * and process-lifetime quarantine. Shared by boot-loaded resident module and
 * transient menu overlays (zero menu, UI, log, or self-test dependencies).
 * GPL-2.0-or-later. */
#include <3ds.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include "cold_code.h"
#include "fixed_loader.h"

extern int __ctr_svchax;

enum {
 LOADER_STATE_MASK = 0x0Fu,
 LOADER_ACTIVE = 1u,
 LOADER_QUARANTINED = 2u,
 LOADER_PERM_SHIFT = 4u,
};

/* One initialized byte in BB_MENU_DATA (low nibble: state, high nibble: last publish perm). */
BB_MENU_DATA static unsigned char loader_state = LOADER_ACTIVE;

static PSX3D_COLD __attribute__((target("arm"))) void clear_icache(void)
{
 /* Luma documented cache SVCs (0x92: flush the data cache, 0x94: invalidate the instruction cache). */
 __asm__ volatile("svc 0x92\n\tsvc 0x94\n\t" ::: "r0", "r1", "r2", "r3", "r12", "memory");
}

PSX3D_COLD bool bb_fixed_loader_quarantined(void)
{
#ifdef BB_MENU_OVERLAY_TEST   /* test builds: menu overlays unavailable while this marker is on the card */
 if(!access("sdmc:/3ds/BreadBox/test-overlays-off",F_OK))return true;
#endif
 return (loader_state & LOADER_STATE_MASK) == LOADER_QUARANTINED;
}

PSX3D_COLD void bb_fixed_loader_quarantine(void)
{
 loader_state = (unsigned char)((loader_state & ~LOADER_STATE_MASK) | LOADER_QUARANTINED);
}

PSX3D_COLD unsigned bb_fixed_last_publish_perm(void)
{
 return (unsigned)(loader_state >> LOADER_PERM_SHIFT);
}

PSX3D_COLD static void set_publish_perm(unsigned perm)
{
 loader_state = (unsigned char)((loader_state & LOADER_STATE_MASK) | ((perm & 0x0Fu) << LOADER_PERM_SHIFT));
}

PSX3D_COLD bool bb_fixed_loader_in_emulator(void)
{
 s64 out = 0;
 return R_SUCCEEDED(svcGetSystemInfo(&out, 0x20000, 0)) && out > 0;
}

PSX3D_COLD static bool span_ok(uint32_t base, size_t span, bool need_read)
{
 u32 addr = base;
 const u32 limit = base + (u32)span;
 if(limit <= addr)
  return false;
 while(addr < limit) {
  MemInfo info = {0};
  PageInfo page = {0};
  if(R_FAILED(svcQueryMemory(&info, &page, addr)) || info.size == 0)
   return false;
  if(need_read) {
   if(info.state == MEMSTATE_FREE || (info.perm & MEMPERM_READ) == 0)
    return false;
  } else if(info.state != MEMSTATE_FREE) {
   return false;
  }
  u32 next = info.base_addr + info.size;
  if(next <= addr)
   return false;
  addr = next;
 }
 return true;
}

PSX3D_COLD bool bb_fixed_slot_is_free(uint32_t base, size_t span)
{
 return span_ok(base, span, false);
}

PSX3D_COLD void *bb_fixed_slot_commit(uint32_t base, size_t span)
{
 if((base & (BB_OVERLAY_PAGE_BYTES - 1u)) ||
    span < BB_OVERLAY_PAGE_BYTES || span > BB_FIXED_VA_MAX_BYTES ||
    (span & (BB_OVERLAY_PAGE_BYTES - 1u)) || !span_ok(base, span, false))
  return NULL;
 u32 out = 0;
 Result rc = svcControlMemory(&out, base, 0, (u32)span,
                              MEMOP_ALLOC | MEMOP_LINEAR_FLAG, MEMPERM_READWRITE);
 if(R_FAILED(rc))
  rc = svcControlMemory(&out, base, 0, (u32)span, MEMOP_ALLOC, MEMPERM_READWRITE);
 if(R_FAILED(rc) || out != base)
  return NULL;
 return (void *)(uintptr_t)out;
}

PSX3D_COLD static bool publish_slot(uint32_t base, size_t code_bytes, bool allow_emu_rw)
{
 if(bb_fixed_loader_in_emulator()) {
  if(!allow_emu_rw)
   return false;
  if(!span_ok(base, code_bytes, true))
   return false;
  set_publish_perm(MEMPERM_READWRITE);
  /* The emulator caches translated code per address: clear I-cache so a reloaded image never runs stale code. */
  clear_icache();
  return true;
 }
 if(!__ctr_svchax)
  return false;
 Handle process = 0;
 if(R_FAILED(svcDuplicateHandle(&process, CUR_PROCESS_HANDLE)))
  return false;
 Result rc = svcFlushProcessDataCache(process, base, (u32)code_bytes);
 unsigned perm = BB_OVERLAY_RX_PERM;
 if(R_SUCCEEDED(rc)) {
  /* Try RX (perm 5) first where the kernel allows it; fall back to perm 7 (RWX). */
  rc = svcControlProcessMemory(process, base, 0, (u32)code_bytes,
                               MEMOP_PROT, BB_OVERLAY_RX_PERM);
  if(R_FAILED(rc)) {
   perm = BB_OVERLAY_CODE_PERM;
   rc = svcControlProcessMemory(process, base, 0, (u32)code_bytes,
                                MEMOP_PROT, BB_OVERLAY_CODE_PERM);
  }
 }
 svcCloseHandle(process);
 if(R_FAILED(rc) || !span_ok(base, code_bytes, true))
  return false;
 set_publish_perm(perm);
 clear_icache();
 return true;
}

PSX3D_COLD bool bb_fixed_slot_publish(uint32_t base, size_t code_bytes)
{
#if defined(BB_MENU_OVERLAY_TEST) || defined(BB_UI_FIXTURES)
 return publish_slot(base, code_bytes, true);
#else
 return publish_slot(base, code_bytes, false);
#endif
}

PSX3D_COLD static void poison_span(uint32_t base, size_t span)
{
 volatile uint32_t *words = (volatile uint32_t *)(uintptr_t)base;
 const size_t count = span / sizeof(uint32_t);
 for(size_t i = 0; i < count; i++)
  words[i] = 0xe7f000f0u; /* ARM permanently-undefined trap (udf #0) */
}

/* Reprotect every non-free sub-block back to RW before MEMOP_FREE so split
 * pages coalesce cleanly back into one contiguous block before free.
 * When poison is true (debug builds), overwrite the pages with ARM udf #0 and
 * flush caches before unmapping so any stale pointer or cached JIT block faults at once. */
PSX3D_COLD bool bb_fixed_slot_release_poison(uint32_t base, size_t span, bool poison)
{
 bool ok = true;
 if(bb_fixed_loader_in_emulator()) {
  if(poison)
   poison_span(base, span);
  else
   memset((void *)(uintptr_t)base, 0, span);
  clear_icache();
 } else {
  Handle process = 0;
  if(R_FAILED(svcDuplicateHandle(&process, CUR_PROCESS_HANDLE))) {
   ok = false;
  } else {
   u32 addr = base;
   const u32 limit = base + (u32)span;
   while(addr < limit) {
    MemInfo info = {0};
    PageInfo page = {0};
    if(R_FAILED(svcQueryMemory(&info, &page, addr)) || info.size == 0) {
     ok = false;
     break;
    }
    u32 end = info.base_addr + info.size;
    if(end <= addr) {
     ok = false;
     break;
    }
    u32 step = end > limit ? limit - addr : end - addr;
    if(info.state != MEMSTATE_FREE &&
       R_FAILED(svcControlProcessMemory(process, addr, 0, step, MEMOP_PROT, MEMPERM_READWRITE)))
     ok = false;
    addr += step;
   }
   if(poison && ok) {
    poison_span(base, span);
    svcFlushProcessDataCache(process, base, (u32)span);
    clear_icache();
   }
   svcCloseHandle(process);
  }
 }
 u32 out = 0;
 Result rc = svcControlMemory(&out, base, 0, (u32)span, MEMOP_FREE, 0);
 return ok && R_SUCCEEDED(rc) && span_ok(base, span, false);
}

PSX3D_COLD bool bb_fixed_slot_release(uint32_t base, size_t span)
{
 return bb_fixed_slot_release_poison(base, span, false);
}

PSX3D_COLD static size_t read_fd(void *ctx, void *dst, size_t bytes)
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

PSX3D_COLD static void *ops_commit(void *ctx, uint32_t base, size_t span)
{
 (void)ctx;
 return bb_fixed_slot_commit(base, span);
}

PSX3D_COLD static bool ops_publish(void *ctx, uint32_t base, size_t code_bytes)
{
 bool allow_emu_rw = ctx ? *(const bool *)ctx : false;
 return publish_slot(base, code_bytes, allow_emu_rw);
}

PSX3D_COLD static bool ops_release(void *ctx, uint32_t base, size_t span)
{
 (void)ctx;
 return bb_fixed_slot_release(base, span);
}

PSX3D_COLD bb_overlay_status bb_fixed_image_load_path(const char *path,
                                                      const bb_fixed_image_spec *spec,
                                                      bb_fixed_loaded *out)
{
 if(!path || !spec || !out)
  return BB_OVERLAY_UNAVAILABLE;
 bool is_required = spec->tag == BB_OVERLAY_TAG_RESIDENT ||
                    spec->tag == BB_OVERLAY_TAG_HOME ||
                    spec->tag == BB_OVERLAY_TAG_INGAME;
 if(!is_required && bb_fixed_loader_quarantined())
  return BB_OVERLAY_QUARANTINED;
 bool in_emu = bb_fixed_loader_in_emulator();
 if(!in_emu) {
  if(!__ctr_svchax) {
   if(!is_required)
    bb_fixed_loader_quarantine();
   return BB_OVERLAY_UNAVAILABLE;
  }
 }
#if !defined(BB_MENU_OVERLAY_TEST) && !defined(BB_UI_FIXTURES)
 else if(!is_required) {
  bb_fixed_loader_quarantine();
  return BB_OVERLAY_UNAVAILABLE;
 }
#endif

 int fd = open(path, O_RDONLY);
 if(fd < 0) {
  if(!is_required)
   bb_fixed_loader_quarantine();
  return BB_OVERLAY_IO;
 }

 off_t raw_bytes = lseek(fd, 0, SEEK_END);
 bb_overlay_status status = BB_OVERLAY_IO;
 if(raw_bytes >= (off_t)sizeof(bb_overlay_header) && lseek(fd, 0, SEEK_SET) == 0) {
  static const bb_fixed_slot_ops ops = {ops_commit, ops_publish, ops_release};
#if defined(BB_MENU_OVERLAY_TEST) || defined(BB_UI_FIXTURES)
  bool allow_emu_rw = true;
#else
  bool allow_emu_rw = is_required;
#endif
  status = bb_fixed_load_image(&ops, &allow_emu_rw, read_fd, &fd, (size_t)raw_bytes, spec, out);
 }
 close(fd);
 if(status != BB_OVERLAY_OK && !is_required)
  bb_fixed_loader_quarantine();
 return status;
}
