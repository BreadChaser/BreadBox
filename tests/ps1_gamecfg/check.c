#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "app_paths.h"
#include "gamecfg.h"
#include "bb_save.h"
#include "bb_writers.h"

/* The save worker: hold its FIFO to simulate a busy card. */
static void (*held_fn)(void *);
static void *held_arg;
static int writes;
static bool hold_jobs, refuse_jobs;
bool bb_later_try(bb_later_kind kind, void (*fn)(void *), void *arg)
{
 assert(kind == BB_JOB_SETTINGS && !held_fn);
 if (refuse_jobs) return false;
 if (!hold_jobs) fn(arg);
 else { held_fn = fn; held_arg = arg; }
 return true;
}
static void run_held(void)
{
 assert(held_fn);
 void (*fn)(void *) = held_fn;
 held_fn = NULL;
 fn(held_arg);
}
void log_printf(const char *fmt, ...) { (void)fmt; }

#define GAME "Fixture"
#define PATH PSX3D_DIR "/games/" GAME ".ini"
static const char original[] = "screen=2\nrewind=1\nmap_A=3\n";
static const char *remaining;
static const char *fault_prefix = "screen=2\n";
static enum { OK, OPEN_ERROR, READ_ERROR } fault;

static ssize_t prefix_then_error(void *unused, char *out, size_t size)
{
 (void)unused;
 size_t count = strlen(remaining);
 if (!count) { errno = EIO; return -1; }
 if (count > size) count = size;
 memcpy(out, remaining, count);
 remaining += count;
 return count;
}

FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *mode)
{
 if (!strcmp(path, PATH ".tmp") && *mode == 'w') writes++;
 if (fault == OK || strcmp(path, PATH) || *mode != 'r')
  return __real_fopen(path, mode);
 int injected = fault;
 fault = OK;
 if (injected == OPEN_ERROR) { errno = EIO; return NULL; }
 remaining = fault_prefix;
 return fopencookie(NULL, "r", (cookie_io_functions_t){.read = prefix_then_error});
}

static void write_text(const char *path, const char *text)
{
 FILE *file = fopen(path, "w");
 assert(file && fputs(text, file) >= 0 && !fclose(file));
}

static void kept_text(const char *path, const char *expected)
{
 char bytes[4096] = {0};
 size_t size = strlen(expected);
 FILE *file = fopen(path, "r");
 assert(file && size < sizeof(bytes) && fread(bytes, 1, sizeof(bytes), file) == size);
 assert(!fclose(file) && !memcmp(bytes, expected, size));
}

static void kept(const char *path) { kept_text(path, original); }

static void recover_oversized(void)
{
 const char *cases[] = {
  "abcdefghijklmnopqrstuvwxyz012345=1\n",
  "future=abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789__\n",
  "# This is an over-long comment. "
  "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
  "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789\n"
 };
 char many_keys[1024] = "";
 for (unsigned i = 0; i < 65; i++)
  snprintf(many_keys + strlen(many_keys), sizeof(many_keys) - strlen(many_keys), "future_%u=1\n", i);
 for (unsigned i = 0; i <= sizeof(cases) / sizeof(*cases); i++) {
  unsigned backup_only = i == sizeof(cases) / sizeof(*cases);
  const char *contents = backup_only ? many_keys : cases[i];
  const char *path = backup_only ? PATH ".bak" : PATH;
  const char *parked = backup_only ? PATH ".bak.bad" : PATH ".bad2";
  write_text(path, contents);
  if (!backup_only) {
   write_text(PATH ".bad", "kept collision\n");
   write_text(PATH ".bak", original);
  }
  gamecfg_open(GAME);
  assert(gamecfg_read_failed() && gamecfg_can_start_over());
  gamecfg_set_int("screen", 1);
  assert(!gamecfg_reset());
  kept_text(path, contents);
  if (!backup_only) {
   fault_prefix = contents;
   fault = READ_ERROR;
   assert(!gamecfg_start_over() && fault == OK);
   kept_text(path, contents);
   kept(PATH ".bak");
  }
  assert(gamecfg_start_over() && !gamecfg_read_failed());
  kept_text(parked, contents);
  if (!backup_only) {
   kept_text(PATH ".bad", "kept collision\n");
   kept(PATH ".bak.bad");
   assert(!remove(PATH ".bak.bad") && !remove(PATH ".bad"));
  }
  assert(!remove(parked));
  gamecfg_set_int("screen", 1);
  gamecfg_open(GAME);
  assert(!gamecfg_read_failed() && gamecfg_int("screen", -1) == 1);
  assert(!remove(PATH));
 }
}

int main(void)
{
 assert(!mkdir("sdmc:", 0700));
 assert(!mkdir("sdmc:/3ds", 0700));
 assert(!mkdir(PSX3D_DIR, 0700));
 assert(!mkdir(PSX3D_DIR "/games", 0700));
 write_text(PATH, original);
 /* A direct launch loads the file before any pre-launch Settings screen. */
 hold_jobs = true;
 gamecfg_load(GAME);
 gamecfg_set_int("screen", 1);
 assert(held_fn);
 gamecfg_open(GAME);
 assert(gamecfg_int("screen", 0) == 1);
 run_held();
 hold_jobs = false;
 assert(!remove(PATH));
 assert(!remove(PATH ".bak") || errno == ENOENT);
 write_text(PATH, original);
 writes = 0;
 for (int error = OPEN_ERROR; error <= READ_ERROR; error++) {
  fault = error;
  gamecfg_open(GAME);
  assert(fault == OK && !gamecfg_get("screen"));
  gamecfg_set_int("screen", 1);
  kept(PATH);
  gamecfg_unset("rewind");
  assert(!gamecfg_reset());
  assert(!gamecfg_can_start_over() && !gamecfg_start_over());
  kept(PATH);
 }
 gamecfg_open(GAME);
 assert(gamecfg_int("screen", 0) == 2 && gamecfg_int("rewind", 0) == 1);
 gamecfg_set_int("screen", 1);
 gamecfg_end();
 gamecfg_open(GAME);
 assert(gamecfg_int("screen", 0) == 1 && gamecfg_int("rewind", 0) == 1 && gamecfg_int("map_A", 0) == 3);
 assert(!remove(PATH));
 write_text(PATH ".tmp", "screen=");
 gamecfg_open(GAME);
 gamecfg_set_int("screen", 2);
 gamecfg_end();
 gamecfg_open(GAME);
 assert(gamecfg_int("screen", 0) == 2 && !gamecfg_get("rewind"));
 assert(!remove(PATH));
 write_text(PATH ".bak", original);
 gamecfg_open(GAME);
 assert(gamecfg_int("screen", 0) == 2 && gamecfg_int("map_A", 0) == 3);
 /* read where it is: loading renames nothing (a start refused after loading leaves it as it was) */
 kept(PATH ".bak");
 assert(access(PATH, F_OK) != 0);
 gamecfg_set_int("screen", 1);   /* the next write puts the primary back */
 gamecfg_end();
 assert(access(PATH, F_OK) == 0 && access(PATH ".bak", F_OK) != 0);
 assert(!remove(PATH));

 /* A slow card can hold the worker while both games are edited. A hundred
  * changes still require only one job, and each game's latest edit survives. */
 write_text(PATH, original);
 hold_jobs = true; writes = 0;
 gamecfg_open(GAME);
 for (int i = 0; i < 100; i++) gamecfg_set_int("screen", i);
 gamecfg_unset("rewind");
 gamecfg_open("Other");
 gamecfg_set_int("screen", 2);
 assert(writes == 0 && bb_writers_busy() && !bb_writers_try_exclusive());
 kept(PATH);
 gamecfg_load(GAME);
 assert(!gamecfg_read_failed() && gamecfg_int("screen", -1) == 2);
 gamecfg_open(GAME);
 assert(!gamecfg_read_failed() && gamecfg_int("screen", -1) == 99 && !gamecfg_get("rewind"));
 run_held();
 assert(writes == 1 && !bb_writers_busy());
 kept_text(PATH, "screen=99\nmap_A=3\n");
 gamecfg_load(GAME);
 assert(!gamecfg_read_failed() && gamecfg_int("screen", -1) == 99);
 kept_text(PSX3D_DIR "/games/Other.ini", "screen=2\n");

 gamecfg_set_int("screen", 2);
 assert(gamecfg_reset() && writes == 1);
 gamecfg_open(GAME);
 assert(!gamecfg_read_failed() && !gamecfg_get("screen"));
 run_held();
 assert(writes == 1 && access(PATH, F_OK) != 0 && !bb_writers_busy());
 gamecfg_open(GAME);
 assert(!gamecfg_read_failed() && !gamecfg_get("screen"));
 assert(!remove(PSX3D_DIR "/games/Other.ini"));

 refuse_jobs = true;
 assert(!gamecfg_reset() && !held_fn && !bb_writers_busy());
 refuse_jobs = hold_jobs = false;
 recover_oversized();
 puts("PlayStation game settings are written by the save worker (one write for a run of changes), keep files after open/mid-read failures, and Start over parks fully read unsupported settings byte for byte");
 return 0;
}
