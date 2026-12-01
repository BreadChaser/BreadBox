/* A file namespace with observable completed operations. A cut abandons the
 * production call stack after the chosen operation, leaving the bytes alone. */
#include <dirent.h>
#include <errno.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { LEGACY, A, B, STAGE, FILES, CAP = 509 };
enum io {
 LIST_OPEN, LIST_READ, LIST_CLOSE, READ_OPEN, FETCH, READ_CLOSE,
 WRITE_OPEN, WRITE, FLUSH, SYNC, SEEK, VERIFY, WRITE_CLOSE, UNLINK, PUBLISH
};
static const char *const names[] = {
 "postcard-failed", "postcard-failed.1", "postcard-failed.2", "postcard-failed.stage"
};
struct image { int len; unsigned char bytes[CAP]; };
static struct image disk[FILES];
static int step, inject, second, cut, hits, file_opens, dir_opens, publishes, removals;
static int sticky_files, sticky_op, sticky_left;
static int short_write, idx;
static enum io last_io;
static int list_result, top_file;
static bool read_ok[FILES], absent[FILES], listing;
static time_t seconds = 100;
static jmp_buf cut_jump;
static char context[160];

#define CHECK(expr) do { if (!(expr)) { \
 fprintf(stderr, "%s (step %d, I/O %d): %s, line %d\n", context, step, last_io, #expr, __LINE__); \
 exit(1); \
} } while (0)

static int file_index(const char *path)
{
 const char *name = strrchr(path, '/');
 for (int i = 0; i < FILES; i++)
  if (!strcmp(names[i], name ? name + 1 : path)) return i;
 CHECK(false);
 return -1;
}

static bool fault(enum io op, int file)
{
 step++;
 last_io = op;
 bool sticky = file >= 0 && (sticky_files & (1 << file)) &&
  (int)op == sticky_op && sticky_left;
 if (sticky && sticky_left > 0) sticky_left--;
 bool fail = sticky || step == inject || step == second;
 if (fail) { hits++; errno = EIO; }
 return fail;
}

static void after(void)
{
 if (step == cut) longjmp(cut_jump, 1);
}

DIR *__wrap_opendir(const char *path)
{
 (void)path;
 dir_opens++;
 list_result = 0;
 idx = 0;
 memset(read_ok, 0, sizeof(read_ok));
 memset(absent, 0, sizeof(absent));
 listing = !fault(LIST_OPEN, -1);
 after();
 return listing ? (DIR *)&idx : NULL;
}

struct dirent *__wrap_readdir(DIR *dir)
{
 CHECK(dir == (DIR *)&idx && listing);
 bool fail = fault(LIST_READ, -1);
 struct dirent *result = NULL;
 static struct dirent entry;
 if (fail) list_result = -1;
 else {
  while (idx < FILES && disk[idx].len < 0) idx++;
  if (idx < FILES) { strcpy(entry.d_name, names[idx++]); result = &entry; }
  else list_result = 1;
 }
 after();
 return result;
}

int __wrap_closedir(DIR *dir)
{
 CHECK(dir == (DIR *)&idx);
 bool fail = fault(LIST_CLOSE, -1);
 listing = !fail && list_result == 1;
 if (listing)
  for (int i = 0; i < FILES; i++) absent[i] = disk[i].len < 0;
 after();
 return fail ? -1 : 0;
}

static struct { int file; bool write, error, fetched, flushed, synced, verified; } handle;

FILE *__wrap_fopen(const char *path, const char *mode)
{
 int file = file_index(path);
 bool write = strchr(mode, 'w') != NULL;
 file_opens++;
 bool fail = fault(write ? WRITE_OPEN : READ_OPEN, file);
 if (write) {
  CHECK(file == STAGE && listing && (absent[file] || read_ok[file]));
  if (!fail) disk[file].len = 0;
 } else read_ok[file] = false;
 handle.file = file;
 handle.write = write;
 handle.error = handle.fetched = handle.flushed = handle.synced = handle.verified = false;
 after();
 return !fail && (write || disk[file].len >= 0) ? (FILE *)&handle : NULL;
}

size_t __wrap_fread(void *bytes, size_t size, size_t n, FILE *f)
{
 CHECK(f == (FILE *)&handle && size == 1);
 bool fail = fault(handle.write ? VERIFY : FETCH, handle.file);
 struct image *p = &disk[handle.file];
 size_t len = (size_t)p->len < n ? (size_t)p->len : n;
 if (fail) len /= 2;
 memcpy(bytes, p->bytes, len);
 handle.error = fail;
 handle.fetched = !fail;
 if (handle.write) handle.verified = !fail;
 after();
 return len;
}

int __wrap_ferror(FILE *f)
{
 CHECK(f == (FILE *)&handle);
 return handle.error;
}

size_t __wrap_fwrite(const void *bytes, size_t size, size_t n, FILE *f)
{
 CHECK(f == (FILE *)&handle && handle.write && size == 1 && n <= CAP);
 bool fail = fault(WRITE, handle.file);
 if (fail) n = (size_t)short_write;
 CHECK(n <= CAP);
 memcpy(disk[handle.file].bytes, bytes, n);
 disk[handle.file].len = (int)n;
 after();
 return n;
}

int __wrap_fflush(FILE *f)
{
 CHECK(f == (FILE *)&handle && handle.write);
 handle.flushed = !fault(FLUSH, handle.file);
 after();
 return handle.flushed ? 0 : -1;
}

int __wrap_fileno(FILE *f)
{
 CHECK(f == (FILE *)&handle);
 return 42;
}

int __wrap_fsync(int fd)
{
 CHECK(fd == 42 && handle.flushed);
 handle.synced = !fault(SYNC, handle.file);
 after();
 return handle.synced ? 0 : -1;
}

int __wrap_fseek(FILE *f, long offset, int origin)
{
 CHECK(f == (FILE *)&handle && offset == 0 && origin == SEEK_SET);
 bool fail = fault(SEEK, handle.file);
 after();
 return fail ? -1 : 0;
}

int __wrap_fclose(FILE *f)
{
 CHECK(f == (FILE *)&handle);
 bool fail = fault(handle.write ? WRITE_CLOSE : READ_CLOSE, handle.file);
 if (handle.write) handle.verified &= !fail;
 else read_ok[handle.file] = !fail && handle.fetched && !handle.error;
 after();
 return fail ? -1 : 0;
}

int __wrap_remove(const char *path)
{
 int file = file_index(path);
 CHECK(listing && read_ok[file] && file != top_file);
 CHECK((handle.synced && handle.verified) ||
       (top_file > LEGACY && read_ok[top_file] && (disk[top_file].bytes[13] & 2)));
 bool fail = fault(UNLINK, file);
 if (!fail) { disk[file].len = -1; removals++; }
 after();
 return fail ? -1 : 0;
}

static void published(int file);
int __wrap_rename(const char *source, const char *target)
{
 int file = file_index(target);
 CHECK(file_index(source) == STAGE && (file == A || file == B));
 CHECK(listing && (read_ok[file] || absent[file]) && disk[file].len < 0);
 CHECK(handle.synced && handle.verified && disk[STAGE].len == 508);
 bool fail = fault(PUBLISH, file);
 if (!fail) {
  disk[file] = disk[STAGE];
  disk[STAGE].len = -1;
  publishes++;
  published(file);
 }
 after();
 return fail ? -1 : 0;
}

int __wrap_clock_gettime(clockid_t clock, struct timespec *out)
{
 CHECK(clock == CLOCK_MONOTONIC);
 *out = (struct timespec){.tv_sec = seconds};
 return 0;
}
