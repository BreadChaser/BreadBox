/* The Game Boy core's image: loaded into the executable arena when a game starts, dropped when it ends.
 * GPL-2.0-or-later. docs/dev/loadable-core.md.
 *
 * The core is linked on its own at the first whole page of the arena (tools/build/core-loadable.py), so the app keeps
 * exactly the shipping layout. A launch reads romfs:/cores/gb.bin straight into that place, checks its header against
 * this app (include/breadbox/core_blob.h) before anything of it runs, then makes it visible to instruction fetch the way
 * the arena's own claim does (data cache flush of the range, then the same plain cache calls). The arena claim made the
 * whole range readable, writable and executable and zeroed it; its release zeroes it again, so the PS1 and GBA cores
 * find the arena as they always did. The file is read in 64 KiB requests straight into place. */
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
#include "gb_blob.h"
#include "../../build/systems/gb/loadable.h"

BB_MENU_OBJECT;

extern unsigned char ndrc_bss[];
extern const uint8_t bb_core_app_id[BB_CORE_BLOB_ID_BYTES];   /* gb_app_id.c, written after the link */
extern void gpsp_ctr_clear_cache(void);                       /* the plain cache calls the arena claim uses */

const bb_core_blob_header *bb_gb_blob;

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

/* The notice of a refused image (main.c shows the first line as its title). */
static const char *why(bb_blob_status st)
{
 switch(st) {
 case BB_BLOB_OPEN: return "Could not start the game\nThe Game Boy part of BreadBox is missing. Reinstall BreadBox.";
 case BB_BLOB_EXEC: return "Could not start the game\nGame Boy games need Luma3DS (not available in an emulator).";
 case BB_BLOB_SIZE: case BB_BLOB_SHORT: case BB_BLOB_CRC: case BB_BLOB_CHANGED: return "Could not start the game\nThe Game Boy part of BreadBox could not be read. Reinstall BreadBox.";
 default: return "Could not start the game\nThe Game Boy part of BreadBox is from another version. Reinstall BreadBox.";
 }
}

bool bb_gb_blob_load(char *error, size_t cap)
{
 u64 t0 = svcGetSystemTick();
 uintptr_t base = image_base();
 bb_blob_status st = BB_BLOB_OPEN;
 bb_gb_blob = NULL;
 /* Plain read() calls: each is one file-system request of up to 64 KiB straight into the arena (an unbuffered stdio
  * stream would read one byte per request). */
 int fd = open("romfs:/cores/gb.bin", O_RDONLY);
 off_t size = fd >= 0 ? lseek(fd, 0, SEEK_END) : -1;
 if(fd >= 0)
  st = BB_BLOB_SHORT;
 if(size > 0 && lseek(fd, 0, SEEK_SET) == 0) {
  size_t bytes = (size_t)size;
  /* The claim made exactly the arena's pages executable; the image must lie in them. */
  size_t pages = (BB_GB_LOADABLE_BYTES + 4095) & ~(size_t)4095;
  if(!bb_exec_ready(base, pages))
   st = BB_BLOB_EXEC;
  else
   st = bb_core_blob_read(file_read, &fd, bytes, (unsigned char *)base, base, BB_GB_LOADABLE_BYTES, bb_core_app_id);
 }
 if(fd >= 0)
  close(fd);
 if(st == BB_BLOB_OK) {
  const bb_core_blob_header *h = (const bb_core_blob_header *)base;
  Handle process = 0;
  Result rc = svcDuplicateHandle(&process, CUR_PROCESS_HANDLE);
  if(R_SUCCEEDED(rc)) {
   rc = svcFlushProcessDataCache(process, base, h->mem_bytes);
   svcCloseHandle(process);
  }
  if(R_FAILED(rc)) {
   memset((void *)base, 0, h->mem_bytes);
   st = BB_BLOB_EXEC;
   log_printf("gb: core image data cache flush rc=%08lx\n", (unsigned long)(u32)rc);
  } else {
   gpsp_ctr_clear_cache();
   bb_gb_blob = h;
   log_printf("gb: core image at %08lx, %lu bytes, %lu in memory, app %02x%02x%02x%02x, loaded in %lu ms\n",
              (unsigned long)base, (unsigned long)h->file_bytes, (unsigned long)h->mem_bytes, h->app_id[0], h->app_id[1],
              h->app_id[2], h->app_id[3], (unsigned long)((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000)));
   return true;
  }
 }
 log_printf("gb: core image refused (%d, errno %d)\n", (int)st, errno);
 snprintf(error, cap, "%s", why(st));
 return false;
}

void bb_gb_blob_unload(void)
{
 /* The image itself is zeroed with the arena when the session releases it. */
 bb_gb_blob = NULL;
}
