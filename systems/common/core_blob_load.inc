/* Copy one core image into its claimed executable arena. GPL-2.0-or-later.
 * Included by a system's adapter with its file name, capacity and error text.
 * The arena claim makes the pages executable and clears them again on release.
 * Read directly into that arena and make the validated image visible to instruction fetch. */
#include <3ds.h>
#include <errno.h>
#include <stdio.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "app_log.h"
#include "bb_arena.h"
#include "cold_code.h"
#include "core_blob.h"

#ifdef BB_SHARED_CORE_BLOB_READ
#define BB_READ_CORE_IMAGE bb_core_blob_read_shared
#else
#define BB_READ_CORE_IMAGE bb_core_blob_read
#endif

BB_MENU_OBJECT;

extern unsigned char ndrc_bss[];
extern const uint8_t bb_core_app_id[BB_CORE_BLOB_ID_BYTES];   /* gb_app_id.c, written after the link */
extern void gpsp_ctr_clear_cache(void);                       /* the plain cache calls the arena claim uses */

const bb_core_blob_header *BB_LOADER_BLOB;

static uintptr_t image_base(void) { return ((uintptr_t)ndrc_bss + 4095) & ~(uintptr_t)4095; }

/* Up to n bytes into dst; fewer only at the end of the file or on an error (the reader then refuses the image). */
static size_t file_read(void *ctx, void *dst, size_t n)
{
 size_t got = 0;
 while(got < n) {
  ssize_t r = read(*(int *)ctx, (unsigned char *)dst + got, n - got);
  if(r <= 0)
   break;
  got += (size_t)r;
 }
 return got;
}

bool BB_LOADER_LOAD(char *error, size_t cap)
{
 u64 t0 = svcGetSystemTick();
 uintptr_t base = image_base();
 bb_blob_status st = BB_BLOB_OPEN;
#ifdef BB_LOADER_EMULATOR_TEST
 const bool emulated = BB_LOADER_EMULATOR_TEST();
#else
 const bool emulated = false;
#endif
 BB_LOADER_BLOB = NULL;
 /* Plain read() calls: each is one file-system request of up to 64 KiB straight into the arena (an unbuffered stdio
  * stream would read one byte per request). */
 int fd = open("romfs:/cores/" BB_LOADER_ID ".bin", O_RDONLY);
 off_t size = fd >= 0 ? lseek(fd, 0, SEEK_END) : -1;
 if(fd >= 0)
  st = BB_BLOB_SHORT;
 if(size > 0 && lseek(fd, 0, SEEK_SET) == 0) {
  size_t bytes = (size_t)size;
  /* The claim made exactly the arena's pages executable; the image must lie in them. */
  size_t pages = (BB_LOADER_BYTES + 4095) & ~(size_t)4095;
  if(!bb_exec_ready(base, pages) && !(emulated && bb_exec_held()))
   st = BB_BLOB_EXEC;
  else {
#ifdef BB_MULTIPLE_LOADABLE_CORES
   uint8_t id[BB_CORE_BLOB_ID_BYTES];
   bb_core_blob_image_id(id, bb_core_app_id, BB_LOADER_ID);
   st = BB_READ_CORE_IMAGE(file_read, &fd, bytes, (unsigned char *)base, base, BB_LOADER_BYTES, id);
#else
   st = BB_READ_CORE_IMAGE(file_read, &fd, bytes, (unsigned char *)base, base, BB_LOADER_BYTES, bb_core_app_id);
#endif
  }
 }
 if(fd >= 0)
  close(fd);
 if(st == BB_BLOB_OK) {
  const bb_core_blob_header *h = (const bb_core_blob_header *)base;
  Result rc = 0;
  if(!emulated) {
   Handle process = 0;
   rc = svcDuplicateHandle(&process, CUR_PROCESS_HANDLE);
   if(R_SUCCEEDED(rc)) {
    rc = svcFlushProcessDataCache(process, base, h->mem_bytes);
    svcCloseHandle(process);
   }
  }
  if(R_FAILED(rc)) {
   memset((void *)base, 0, h->mem_bytes);
   st = BB_BLOB_EXEC;
   log_printf(BB_LOADER_ID ": core image data cache flush rc=%08lx\n", (unsigned long)(u32)rc);
  } else {
   if(!emulated)
    gpsp_ctr_clear_cache();
   BB_LOADER_BLOB = h;
   log_printf(BB_LOADER_ID ": core image at %08lx, %lu bytes, %lu in memory, app %02x%02x%02x%02x, loaded in %lu ms\n",
              (unsigned long)base, (unsigned long)h->file_bytes, (unsigned long)h->mem_bytes, h->app_id[0], h->app_id[1],
              h->app_id[2], h->app_id[3], (unsigned long)((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000)));
   return true;
  }
 }
 log_printf(BB_LOADER_ID ": core image refused (%d, errno %d)\n", (int)st, errno);
 snprintf(error, cap, "%s", BB_LOADER_REASON(st));
 return false;
}

void BB_LOADER_UNLOAD(void)
{
 /* The image itself is zeroed with the arena when the session releases it. */
 BB_LOADER_BLOB = NULL;
}

#undef BB_READ_CORE_IMAGE
