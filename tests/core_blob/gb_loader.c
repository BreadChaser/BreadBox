/* Exercise the actual GB device loader with an empty image and an absent image. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <3ds.h>
#include "gb_blob.h"

unsigned char ndrc_bss[4096] __attribute__((aligned(4096)));
const uint8_t bb_core_app_id[BB_CORE_BLOB_ID_BYTES];
static bool have_image;

int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, ...)
{
 assert(!strcmp(path, "romfs:/cores/gb.bin") && flags == O_RDONLY);
 if(have_image)
  return __real_open("/dev/null", O_RDONLY);
 errno = ENOENT;
 return -1;
}

u64 svcGetSystemTick(void) { return 0; }
void log_printf(const char *format, ...) { (void)format; }
bool bb_exec_ready(uintptr_t begin, size_t size) { (void)begin; (void)size; assert(0); }
Result svcDuplicateHandle(Handle *handle, Handle source) { (void)handle; (void)source; assert(0); }
Result svcFlushProcessDataCache(Handle handle, uintptr_t address, size_t size)
{
 (void)handle; (void)address; (void)size; assert(0);
}
Result svcCloseHandle(Handle handle) { (void)handle; assert(0); }
void gpsp_ctr_clear_cache(void) { assert(0); }

int main(void)
{
 char reason[160];
 assert(!bb_gb_blob_load(reason, sizeof(reason)) && !bb_gb_blob);
 assert(strstr(reason, "is missing."));
 have_image = true;
 assert(!bb_gb_blob_load(reason, sizeof(reason)) && !bb_gb_blob);
 assert(strstr(reason, "could not be read."));
}
