/* Exercise both device loaders with an absent, empty, valid and swapped image. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <3ds.h>
#include "gb_blob.h"
#include "nes_blob.h"
#include "../../build/systems/gb/loadable.h"
#include "../../build/systems/nes/loadable.h"

unsigned char ndrc_bss[4096] __attribute__((aligned(4096)));
const uint8_t bb_core_app_id[BB_CORE_BLOB_ID_BYTES] = {1, 2, 3, 4};
extern const bb_core_blob_header *bb_nes_blob;
static const char *core_path, *fixture_path;
static bool cache_flushed;
static size_t expected_span;

int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, ...)
{
 assert(!strcmp(path, core_path) && flags == O_RDONLY);
 if(fixture_path)
  return __real_open(fixture_path, O_RDONLY);
 errno = ENOENT;
 return -1;
}

u64 svcGetSystemTick(void) { return 0; }
void log_printf(const char *format, ...) { (void)format; }
bool bb_exec_ready(uintptr_t begin, size_t size) { return begin == (uintptr_t)ndrc_bss && size == expected_span; }
Result svcDuplicateHandle(Handle *handle, Handle source) { assert(source == CUR_PROCESS_HANDLE); *handle = 1; return 0; }
Result svcFlushProcessDataCache(Handle handle, uintptr_t address, size_t size)
{
 assert(handle == 1 && address == (uintptr_t)ndrc_bss && size == sizeof(ndrc_bss));
 cache_flushed = true;
 return 0;
}
Result svcCloseHandle(Handle handle) { assert(handle == 1); return 0; }
void gpsp_ctr_clear_cache(void) { assert(cache_flushed); }

static void write_image(const char *system)
{
 uint32_t base = (uintptr_t)ndrc_bss;
 unsigned char bytes[256] = {0};
 bb_core_blob_header h = {
  .magic = BB_CORE_BLOB_MAGIC, .format = BB_CORE_BLOB_FORMAT, .header_bytes = sizeof(h),
  .entries = BB_CORE_BLOB_ENTRIES, .base = base, .file_bytes = sizeof(bytes), .mem_bytes = sizeof(ndrc_bss),
  .text_start = base + sizeof(h), .text_end = base + sizeof(bytes),
  .init_start = base + sizeof(bytes), .init_end = base + sizeof(bytes),
  .fini_start = base + sizeof(bytes), .fini_end = base + sizeof(bytes)
 };
 for(unsigned i = 0; i < BB_CORE_BLOB_ENTRIES; i++)
  h.entry[i] = h.text_start;
 bb_core_blob_image_id(h.app_id, bb_core_app_id, system);
 memcpy(bytes, &h, sizeof(h));
 h.image_crc = bb_core_blob_image_crc(bytes, sizeof(bytes));
 memcpy(bytes, &h, sizeof(h));
 int fd = __real_open("image.bin", O_WRONLY | O_CREAT | O_TRUNC, 0600);
 assert(fd >= 0 && write(fd, bytes, sizeof(bytes)) == sizeof(bytes) && close(fd) == 0);
 fixture_path = "image.bin";
}

int main(void)
{
 char reason[160];
 core_path = "romfs:/cores/gb.bin";
 expected_span = BB_GB_LOADABLE_BYTES;
 assert(!bb_gb_blob_load(reason, sizeof(reason)) && !bb_gb_blob);
 assert(strstr(reason, "is missing."));
 fixture_path = "/dev/null";
 assert(!bb_gb_blob_load(reason, sizeof(reason)) && !bb_gb_blob);
 assert(strstr(reason, "could not be read."));
 write_image("gb");
 assert(bb_gb_blob_load(reason, sizeof(reason)) && bb_gb_blob && cache_flushed);
 bb_gb_blob_unload();
 assert(!bb_gb_blob);

 core_path = "romfs:/cores/nes.bin";
 expected_span = BB_NES_LOADABLE_BYTES;
 cache_flushed = false;
 assert(!bb_nes_blob_load(reason, sizeof(reason)) && !bb_nes_blob && !cache_flushed);
 write_image("nes");
 assert(bb_nes_blob_load(reason, sizeof(reason)) && bb_nes_blob && cache_flushed);
 bb_nes_blob_unload();
 assert(!bb_nes_blob);

 core_path = "romfs:/cores/gb.bin";
 expected_span = BB_GB_LOADABLE_BYTES;
 cache_flushed = false;
 assert(!bb_gb_blob_load(reason, sizeof(reason)) && !bb_gb_blob && !cache_flushed);
 assert(strstr(reason, "another version."));
}
