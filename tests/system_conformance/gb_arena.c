/* Reclaim the Gambatte arena around the real generated bindings; the session arena (systems/gb/gb_mem.c) under
 * exhaustion, bad frees, callbacks and many launches. GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <dlfcn.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <malloc.h>
#include <unistd.h>
#include <utime.h>
#include <sys/stat.h>
#include "gb_retro.h"
#include "gb_cart.h"
#include "gb_mem.h"
#if defined(__SANITIZE_ADDRESS__)
size_t __sanitizer_get_current_allocated_bytes(void);
#endif

extern const bb_retro_core bb_retro_gb;
extern unsigned char gb_bss_begin[], gb_bss_end[];
extern void (*__bb_gb_init_start[])(void), (*__bb_gb_init_end[])(void);
extern void (*__bb_gb_fini_start[])(void), (*__bb_gb_fini_end[])(void);
const bb_system_t bb_system_gb = {.id = "gb", .abi = BB_SYSTEM_ABI};
static bool claimed;

/* Bytes the process holds from malloc right now. mallinfo2 also walks the bins
 * as the 3DS status publisher does, so a damaged heap fails here too. */
static size_t heap_in_use(void)
{
#if defined(__SANITIZE_ADDRESS__)
 return __sanitizer_get_current_allocated_bytes();
#else
 struct mallinfo2 m = mallinfo2();
 return m.uordblks + m.hblkhd;
#endif
}
static uint64_t now;
static unsigned pictures;
static uint32_t picture_hash;
static bool picture_gray;

bool bb_exec_held(void) { return claimed; }
const bb_system_t *bb_session_system(void) { return claimed ? &bb_system_gb : NULL; }
static uint64_t ticks(void) { return now; }

/* The real arena clears all its bytes. ASan registers globals inside this
 * range, so the fixture must clear raw bytes without checking the redzones. */
__attribute__((no_sanitize_address))
static void reset_arena(void)
{
 for(volatile unsigned char *p = gb_bss_begin; p != gb_bss_end; ++p)
  *p = 0;
}

static bool picture(const void *p, unsigned w, unsigned h, size_t pitch,
                    enum retro_pixel_format format)
{
 assert(p && w == 160 && h == 144 && pitch >= w * 2);
 assert(format == RETRO_PIXEL_FORMAT_RGB565);
 pictures++;
 /* The last picture's fingerprint, and whether every pixel is a pure gray. */
 picture_hash = 2166136261u;
 picture_gray = true;
 for(unsigned y = 0; y < h; ++y)
  for(unsigned x = 0; x < w; ++x) {
   uint16_t px = ((const uint16_t *)((const char *)p + y * pitch))[x];
   picture_hash = (picture_hash ^ px) * 16777619u;
   picture_gray &= (px >> 11) == ((px >> 6) & 31) && (px >> 11) == (px & 31);
  }
 return true;
}

static struct retro_game_info read_cartridge(const char *path)
{
 FILE *f = fopen(path, "rb");
 assert(f && !fseek(f, 0, SEEK_END));
 long bytes = ftell(f);
 assert(bytes >= 0x150 && !fseek(f, 0, SEEK_SET));
 void *rom = malloc((size_t)bytes);
 assert(rom && fread(rom, 1, (size_t)bytes, f) == (size_t)bytes);
 assert(!fclose(f));
 return (struct retro_game_info){.path = path, .data = rom, .size = (size_t)bytes};
}

/* ---- the session arena (systems/gb/gb_mem.c) ----
 * Every block the session allocator gives and takes back is reported here (bb_gb_mem_trace, with the core's call site):
 * no two live blocks may overlap, every core allocation must land in the arena, and a file change can be timed to the
 * moment the core asks for the cartridge's block. */
enum { MAX_LIVE = 16384 };
static struct { unsigned char *p; size_t n; } live[MAX_LIVE];
static unsigned live_count;
static bool tracing, probing;
static FILE *inventory;          /* BB_GB_MEM_INVENTORY=<file>: one line per allocation (phase, bytes, call site, place) */
static const char *phase = "";
static size_t requests_seen, core_in_arena, core_outside, common_in_arena, getline_request;
static const char *mutate_path;
static enum { MUTATE_NONE, MUTATE_APPEND, MUTATE_CHECKSUM, MUTATE_BODY, MUTATE_TIME } mutation;
static size_t mutate_at_bytes, mutate_body_offset, cartridge_block, cartridge_floor;
/* The live block holding the cartridge's ROM (MemPtrs: ROM 16 KiB into its block), found by its header bytes. */
static unsigned char *cartridge_rom(const struct retro_game_info *game)
{
 for(unsigned i = 0; i < live_count; ++i)
  if(live[i].n >= game->size + 0x4000 && !memcmp(live[i].p + 0x4000, game->data, 0x150))
   return live[i].p + 0x4000;
 return NULL;
}

static void mutate_file(void)
{
 struct stat st;
 assert(!stat(mutate_path, &st));
 FILE *f = fopen(mutate_path, "r+b");
 assert(f);
 if(mutation == MUTATE_APPEND) {
  assert(!fseek(f, 0, SEEK_END) && fputc(0x5a, f) != EOF);
 } else if(mutation == MUTATE_CHECKSUM || mutation == MUTATE_BODY) {
  long at = mutation == MUTATE_CHECKSUM ? 0x14d : (long)mutate_body_offset;
  int c;
  assert(!fseek(f, at, SEEK_SET) && (c = fgetc(f)) != EOF && !fseek(f, at, SEEK_SET) && fputc(c ^ 0xff, f) != EOF);
 }
 assert(!fclose(f));
 struct utimbuf keep = {st.st_atime, st.st_mtime + (mutation == MUTATE_TIME ? 10 : 0)};   /* the time stays, unless it is the change */
 assert(!utime(mutate_path, &keep));
 mutation = MUTATE_NONE;
}

/* The function a call site is in (the native leg links with -rdynamic; the static ARM leg has no names). */
/* The call site as an offset in the executable (for addr2line), when the dynamic linker knows it. */
static void *offset_of(void *caller)
{
#ifdef BB_ARENA_NAMES
 Dl_info info;
 if(dladdr(caller, &info) && info.dli_fbase)
  return (void *)((char *)caller - (char *)info.dli_fbase);
#endif
 return caller;
}

static const char *name_of(void *caller)
{
#ifdef BB_ARENA_NAMES
 Dl_info info;
 if(dladdr(caller, &info) && info.dli_sname)
  return info.dli_sname;
#endif
 (void)caller;
 return NULL;
}

/* libretro-common's translation units (Makefile.common: compat, encodings, file, streams, string, time, vfs). */
static bool from_common(const char *name)
{
 static const char *const prefixes[] = {"filestream_", "retro_vfs_", "path_", "fill_pathname", "string_", "strl", "utf",
                                        "local_to_utf8", "rtime_", "word_wrap", "strcasestr_retro", "find_last_slash", NULL};
 for(unsigned i = 0; name && prefixes[i]; ++i)
  if(!strncmp(name, prefixes[i], strlen(prefixes[i])))
   return true;
 return false;
}

void bb_gb_mem_trace(void *p, size_t bytes, int event, void *caller)
{
 if(!tracing)
  return;
 if(!event) {
  for(unsigned i = 0; i < live_count; ++i)
   if(live[i].p == p) {
    live[i] = live[--live_count];
    break;
   }
  return;
 }
 requests_seen++;
 if(probing)
  return;   /* a frontend probe (scope_checks) answers for itself */
 if(mutation != MUTATE_NONE && bytes >= mutate_at_bytes)
  mutate_file();   /* the core has read the head and now asks for the cartridge's block */
 for(unsigned i = 0; i < live_count; ++i)
  if((unsigned char *)p < live[i].p + live[i].n && live[i].p < (unsigned char *)p + (bytes ? bytes : 1)) {
   fprintf(stderr, "allocations overlap: %p+%zu with %p+%zu\n", p, bytes, (void *)live[i].p, live[i].n);
   assert(0);
  }
 if(bytes >= cartridge_floor && !cartridge_block)
  cartridge_block = bytes;   /* the first block as big as the file is the cartridge's */
 assert(live_count < MAX_LIVE);
 live[live_count].p = p, live[live_count++].n = bytes ? bytes : 1;
 bool arena = bb_gb_mem_in_arena(p);
 arena ? core_in_arena++ : core_outside++;
 const char *name = name_of(caller);
 if(name && from_common(name) && arena)
  common_in_arena++;
 if(name && !strcmp(name, "filestream_getline") && !getline_request)
  getline_request = requests_seen;   /* an allocation made while the palette file is open */
 if(inventory)
  fprintf(inventory, "%s\t%zu\t%s\t%p\t%s\n", phase, bytes, name ? name : "?", offset_of(caller), arena ? "arena" : "heap");
}

typedef struct { unsigned char *block; } arena_t;

static void arena_begin(arena_t *a, size_t bytes)
{
 a->block = bytes ? malloc(bytes) : NULL;
 if(bytes) {
  assert(a->block);
  memset(a->block, 0xA5, bytes);
 }
 bb_gb_mem_open(a->block, bytes);
 live_count = 0;
 requests_seen = core_in_arena = core_outside = common_in_arena = getline_request = 0;
 tracing = true;
}

static bb_gb_mem_stats arena_end(arena_t *a)
{
 bb_gb_mem_stats st;
 assert(bb_gb_mem_check());   /* the list is whole whatever happened: a failure never corrupts it */
 bb_gb_mem_close(&st);
 tracing = false;
 bb_gb_mem_test_fail_at = 0;
 free(a->block);
 return st;
}

static const bb_retro_services plain_services = {.ticks = ticks, .ticks_per_second = 1000000, .video = picture};

static bool start(bb_retro_host *host, bb_retro_desc *desc, const struct retro_game_info *game, const bb_retro_services *services)
{
 reset_arena();
 claimed = true;
 now = pictures = 0;
 picture_hash = 2166136261u;
 bool ok = bb_retro_open(host, desc, services ? services : &plain_services, game);
 if(!ok)
  claimed = false;
 return ok;
}

static void stop(bb_retro_host *host)
{
 bb_retro_close(host);
 claimed = false;
}

/* frames: false when a frame did not run (the session ended or the core refused). */
static bool frames(bb_retro_host *host, unsigned n)
{
 for(unsigned frame = 0; frame < n; ++frame) {
  now = host->clock.next;
  if(!bb_retro_step(host, 0) || bb_gb_mem_failed())
   return false;
  bb_retro_pace(host);
 }
 return true;
}

static size_t open_files(void)
{
 size_t n = 0;
 DIR *d = opendir("/proc/self/fd");
 assert(d);
 for(struct dirent *e; (e = readdir(d));)
  n += e->d_name[0] != '.';
 closedir(d);
 return n;
}

/* BreadBox's cheat limits (bb_cheats.h: 20 cheats, codes up to 1023 characters): Game Shark codes, and Game Genie
 * codes with a compare byte (a code without one patches the address in EVERY bank: see run_exhaustion). */
static void max_cheats(char *code, size_t cap, unsigned index, bool genie)
{
 size_t at = 0;
 for(unsigned k = 0; at + 13 < 1023 && at + 13 < cap; ++k) {
  unsigned v = (index * 97 + k * 31) & 0xFF;
  if(genie)   /* value, address (in a switchable bank), compare byte */
   at += (size_t)snprintf(code + at, cap - at, "%s%02X%X-%02XB-%X%XF", at ? "+" : "", v, k & 15, (index * 7 + k) & 0xFF, k & 15, v & 15);
  else        /* type 01, value, address in work RAM */
   at += (size_t)snprintf(code + at, cap - at, "%s01%02X%04X", at ? "+" : "", v, 0xC000 + ((index * 113 + k) & 0x1FFF));
 }
}

/* The session the bound has to hold: the cartridge at its largest settings. Loads, plays, every cheat at its limit
 * (twice: the runner re-applies them after each change), twelve states saved and loaded (the slots and Continue),
 * a reset, a palette change, a quit. Returns the stats. */
static bb_gb_mem_stats max_session(bb_retro_desc *desc, const struct retro_game_info *game, size_t arena_bytes, bool *ran)
{
 arena_t a;
 bb_retro_host host;
 arena_begin(&a, arena_bytes);
 phase = "load";
 *ran = start(&host, desc, game, NULL);
 if(*ran) {
  phase = "play";
  *ran = frames(&host, 300);
  char code[1100];
  for(unsigned round = 0; round < 2 && *ran; ++round) {
   phase = round ? "cheats-again" : "cheats";
   bb_retro_gb.cheat_reset();
   for(unsigned i = 0; i < 20; ++i) {
    max_cheats(code, sizeof(code), i, i & 1);
    assert(strlen(code) <= 1023);
    bb_retro_gb.cheat_set(i, true, code);
   }
   *ran = !bb_gb_mem_failed() && frames(&host, 30);
  }
  phase = "states";
  size_t n = bb_retro_gb.serialize_size();
  void *state = malloc(n ? n : 1);
  assert(state);
  for(unsigned slot = 0; slot < 12 && *ran; ++slot) {
   *ran = n && bb_retro_state_save(&host, state, n, NULL) && frames(&host, 5) &&
          bb_retro_state_load(&host, state, n, true) == BB_STATE_OK && frames(&host, 5);
  }
  free(state);
  if(*ran) {
   phase = "reset";
   bb_retro_gb.reset();
   *ran = frames(&host, 30);
  }
  if(*ran) {
   phase = "options";
   const struct retro_variable *was = desc->variables;
   bb_gb_retro_palette(desc, 2);
   host.dirty = true;
   *ran = frames(&host, 10);
   desc->variables = was;
  }
  phase = "unload";
  bb_retro_gb.cheat_reset();
  stop(&host);
 }
 phase = "";
 return arena_end(&a);
}

static void bound_checks(bb_retro_desc *desc, const struct retro_game_info *game)
{
 bb_gb_retro_palette(desc, 0);
 size_t bound = bb_gb_arena_bytes_from(game->data, game->size);
 bool ran;
 cartridge_block = 0, cartridge_floor = game->size;
 bb_gb_mem_stats st = max_session(desc, game, bound, &ran);
 if(!ran || st.failed) {
  fprintf(stderr, "%s: the bound %zu did not hold: %s, request %zu with %zu in use\n", game->path, bound, st.reason ? st.reason : "?",
          st.failed_request, st.failed_used);
  assert(0);
 }
 /* Everything the core allocated came from the arena and went back to it, its statics' destructors included. */
 assert(core_in_arena > 0 && core_outside == 0 && st.used == 0 && st.blocks_left == 0 && st.handles_closed == 0);
 size_t cartridge = bb_gb_arena_cartridge_bytes(game->data, game->size);
 fprintf(stderr, "arena: %s: bound %zu peak %zu (cartridge %zu, rest %zu) largest %zu, %zu requests, margin %zu\n", game->path, bound,
         st.peak, cartridge, st.peak - cartridge, st.largest, st.requests, bound - st.peak);
 assert(cartridge_block && st.peak + BB_GB_ARENA_MARGIN <= bound);   /* the stated margin is real at the maximum */
}

/* A request the arena cannot serve at any point of a load: the launch fails, nothing aborts or overlaps, the list stays
 * whole, nothing is left on the system heap or open; then a normal launch works. */
static void load_exhaustion(bb_retro_desc *desc, const struct retro_game_info *game)
{
 bb_gb_retro_palette(desc, 0);
 size_t bound = bb_gb_arena_bytes_from(game->data, game->size);
 arena_t a;
 bb_retro_host host;
 arena_begin(&a, bound);
 assert(start(&host, desc, game, NULL));
 size_t load_requests = requests_seen;
 stop(&host);
 assert(!arena_end(&a).failed && load_requests > 10);
 size_t heap = heap_in_use(), files = open_files();
 for(size_t n = 1; n <= load_requests; ++n) {
  arena_begin(&a, bound);
  bb_gb_mem_test_fail_at = n;
  bool opened = start(&host, desc, game, NULL);
  if(opened)
   stop(&host);
  bb_gb_mem_stats st = arena_end(&a);
  if(opened || !st.failed) {
   fprintf(stderr, "%s: a refused request %zu of %zu at load: opened=%d failed=%d\n", game->path, n, load_requests, opened, st.failed);
   assert(0);
  }
  assert(heap_in_use() == heap && open_files() == files);
 }
 /* Natural ends: an arena without room for the cartridge (that one request is larger than the whole arena), and one
  * with room for it but not for the rest. */
 size_t sizes[] = {64 * 1024, bb_gb_arena_cartridge_bytes(game->data, game->size) + 4096};
 for(unsigned i = 0; i < 2; ++i) {
  arena_begin(&a, sizes[i]);
  bool opened = start(&host, desc, game, NULL);
  if(opened)
   stop(&host);
  bb_gb_mem_stats st = arena_end(&a);
  assert(!opened && st.failed && st.failed_request > 0);
  assert(i || st.failed_request > st.arena);
  assert(heap_in_use() == heap && open_files() == files);
 }
 bool ran;
 assert(!max_session(desc, game, bound, &ran).failed && ran);   /* the next launch works */
 fprintf(stderr, "arena: %s: %zu refused requests at load and two small arenas end the launch cleanly\n", game->path, load_requests);
}

/* After a failure the battery is still readable (the runner writes it) and nothing else runs the core. */
static void after_failure(bb_retro_host *host)
{
 unsigned before = pictures;
 assert(bb_retro_gb.serialize_size() == 0);
 now = host->clock.next;
 bb_retro_step(host, 0);
 assert(pictures == before);
 void *ram;
 size_t bytes;
 (void)bb_retro_battery(host, &ram, &bytes);
}

/* Run-time ends: the next request refused during each operation that allocates in play. A cheat is different: one the
 * arena cannot hold (the next request refused, cheats filling the arena, a Game Genie list larger than the whole arena) is
 * refused and rolled back while the game runs on: the cartridge bytes are the file's again, play and states work, and
 * nothing of the attempt is left in the arena. */
static void run_exhaustion(bb_retro_desc *desc, const struct retro_game_info *game)
{
 bb_gb_retro_palette(desc, 0);
 size_t bound = bb_gb_arena_bytes_from(game->data, game->size);
 size_t heap = heap_in_use(), files = open_files();
 enum { AT_CHEAT, AT_STATE_LOAD, AT_RESET, AT_FRAMES, AT_NATURAL, AT_GENIE, POINTS };
 static const char *const names[] = {"cheat", "state load", "reset", "frames", "cheats filling the arena", "a Game Genie list"};
 for(int at = 0; at < POINTS; ++at) {
  arena_t a;
  bb_retro_host host;
  size_t arena_bytes = bound;
  if(at == AT_NATURAL) {   /* just enough for the load and a little play */
   arena_begin(&a, bound);
   assert(start(&host, desc, game, NULL) && frames(&host, 30));
   stop(&host);
   arena_bytes = arena_end(&a).peak + 2048;
  }
  arena_begin(&a, arena_bytes);
  assert(start(&host, desc, game, NULL) && frames(&host, 30));
  size_t state_bytes = bb_retro_gb.serialize_size();
  void *state = malloc(state_bytes);
  assert(state && bb_retro_state_save(&host, state, state_bytes, NULL));
  char code[1100];
  bb_gb_mem_test_fail_at = at < AT_NATURAL ? requests_seen + 1 : 0;
  size_t before = requests_seen;
  uint32_t refused = 0;
  (void)bb_gb_mem_take_refused_cheats();
  switch(at) {
  case AT_CHEAT: max_cheats(code, sizeof(code), 3, false); bb_retro_gb.cheat_set(0, true, code); refused = bb_gb_mem_take_refused_cheats(); break;
  case AT_STATE_LOAD: (void)bb_retro_state_load(&host, state, state_bytes, false); break;
  case AT_RESET: bb_retro_gb.reset(); break;
  case AT_FRAMES: (void)frames(&host, 600); break;
  case AT_NATURAL:
   for(unsigned i = 0; i < 20 && !refused && !bb_gb_mem_failed(); ++i) {
    max_cheats(code, sizeof(code), i, false);
    bb_retro_gb.cheat_set(i, true, code);
    refused = bb_gb_mem_take_refused_cheats();
   }
   break;
  case AT_GENIE: {
   /* Codes without a compare byte at a switchable bank's address: one undo entry per bank and code. */
   size_t len = 0;
   for(unsigned k = 0; len + 8 < 1023; ++k)
    len += (size_t)snprintf(code + len, sizeof(code) - len, "%s%02X5-B3B", len ? "+" : "", k & 0xFF);
   for(unsigned i = 0; i < 20 && !refused && !bb_gb_mem_failed(); ++i) {
    bb_retro_gb.cheat_set(i, true, code);
    refused = bb_gb_mem_take_refused_cheats();
   }
   break;
  }
  }
  bool cheat = at == AT_CHEAT || at == AT_NATURAL || at == AT_GENIE;
  if(cheat && (refused || at != AT_GENIE)) {
   if(!refused || bb_gb_mem_failed()) {
    fprintf(stderr, "%s: %s: refused=%x failed=%d (the cheat must be refused and the session go on)\n", game->path, names[at], refused, bb_gb_mem_failed());
    assert(0);
   }
   size_t whole = game->size / 0x4000 * 0x4000;
   unsigned char *rom = cartridge_rom(game);
   assert(rom && !memcmp(rom, game->data, whole));   /* no half-patched bank */
   unsigned shown = pictures;
   assert(frames(&host, 60) && pictures > shown && bb_retro_state_save(&host, state, state_bytes, NULL) &&
          bb_retro_state_load(&host, state, state_bytes, true) == BB_STATE_OK);
   free(state);
   bb_retro_gb.cheat_reset();
   stop(&host);
   bb_gb_mem_stats st = arena_end(&a);
   assert(!st.failed && st.used == 0 && st.blocks_left == 0);   /* nothing of the refused attempt left behind */
   fprintf(stderr, "arena: %s: %s: refused (cheat %x), the game runs on, cartridge bytes as the file\n", game->path, names[at], refused);
   assert(heap_in_use() == heap && open_files() == files);
   continue;
  }
  free(state);
  if(at < AT_NATURAL && requests_seen == before && !bb_gb_mem_failed()) {
   /* This operation makes no request: there is nothing to refuse (recorded; the other points cover run time). */
   fprintf(stderr, "arena: %s: %s makes no request\n", game->path, names[at]);
   stop(&host);
   assert(!arena_end(&a).failed);
   continue;
  }
  if(at == AT_GENIE && !bb_gb_mem_failed()) {
   fprintf(stderr, "arena: %s: the Game Genie list fits (small cartridge)\n", game->path);
   stop(&host);
   assert(!arena_end(&a).failed);
   continue;
  }
  if(!bb_gb_mem_failed()) {
   fprintf(stderr, "%s: refusing a request during %s did not end the session\n", game->path, names[at]);
   assert(0);
  }
  after_failure(&host);
  stop(&host);
  bb_gb_mem_stats st = arena_end(&a);
  assert(st.failed);
  fprintf(stderr, "arena: %s: %s: session ended (%s, request %zu with %zu in use)\n", game->path, names[at], st.reason, st.failed_request, st.failed_used);
  assert(heap_in_use() == heap && open_files() == files);
 }
 bool ran;
 assert(!max_session(desc, game, bound, &ran).failed && ran);   /* the next launch works */
}

/* The allocator itself: a double free, frees of pointers into the arena that are not live blocks, a realloc of one, and
 * a pointer from the system heap. Each bad one ends the "session" by the unwind (here a test frame), the list stays
 * whole and every live block keeps its bytes. */
static void free_checks(void)
{
 enum { BYTES = 64 * 1024 };
 arena_t a;
 arena_begin(&a, BYTES);
 bb_gb_mem_frame f;
 unsigned char *keep[8];
 assert(bb_gb_mem_enter(&f, false));
 if(setjmp(f.jump))
  assert(0);
 for(unsigned i = 0; i < 8; ++i) {
  keep[i] = bb_gb_mem_malloc(100 + i * 50);
  assert(keep[i] && bb_gb_mem_in_arena(keep[i]));
  memset(keep[i], 0x40 + i, 100 + i * 50);
 }
 bb_gb_mem_free(keep[2]);   /* a free block between live ones */
 bb_gb_mem_leave(&f);
 tracing = false;
 void *system_block = malloc(32);
 assert(system_block);
 /* The arena starts at the first 16-byte unit of the block (bb_gb_mem_open): 32-bit glibc's malloc gives 8-byte
  * alignment, so the block's own address can lie before the arena and is then a system pointer, not a header. */
 void *first_header = (void *)(((uintptr_t)a.block + 15) & ~(uintptr_t)15);
 struct { const char *what; void *p; bool realloc_it; } bad[] = {
  {"double free", keep[2], false}, {"pointer inside a block", keep[3] + 16, false}, {"unaligned pointer", keep[4] + 1, false},
  {"the arena's first header", first_header, false}, {"a pointer into a header", keep[1] - 8, false}, {"realloc inside a block", keep[5] + 32, true},
  {"realloc of a freed block", keep[2], true}};
 for(unsigned i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
  bb_gb_mem_close(NULL);
  bb_gb_mem_open(a.block, BYTES);   /* the same bytes: the old blocks are still laid out there */
  /* reopen forgets the list: rebuild the same layout for each case */
  assert(bb_gb_mem_enter(&f, false));
  volatile bool unwound = false;
  if(!setjmp(f.jump)) {
   for(unsigned k = 0; k < 8; ++k) {
    unsigned char *p = bb_gb_mem_malloc(100 + k * 50);
    assert(p == keep[k]);
    memset(p, 0x40 + k, 100 + k * 50);
   }
   bb_gb_mem_free(keep[2]);
   if(bad[i].realloc_it)
    (void)bb_gb_mem_realloc(bad[i].p, 4000);
   else
    bb_gb_mem_free(bad[i].p);
  } else
   unwound = true;
  bb_gb_mem_leave(&f);
  if(!unwound || !bb_gb_mem_failed() || !bb_gb_mem_check()) {
   fprintf(stderr, "allocator: %s: unwound=%d failed=%d list whole=%d\n", bad[i].what, unwound, bb_gb_mem_failed(), bb_gb_mem_check());
   assert(0);
  }
  for(unsigned k = 0; k < 8; ++k)
   for(unsigned b = 0; k != 2 && b < 100 + k * 50; ++b)
    assert(keep[k][b] == 0x40 + k);
  assert(!bb_gb_mem_enter(&f, false));   /* a failed session runs the core no more */
 }
 /* A pointer from the system heap goes to the system's free (the sanitizer sees it freed exactly once). */
 bb_gb_mem_close(NULL);
 bb_gb_mem_open(a.block, BYTES);
 assert(bb_gb_mem_enter(&f, false));
 if(setjmp(f.jump))
  assert(0);
 bb_gb_mem_free(system_block);
 unsigned char *grown = bb_gb_mem_realloc(NULL, 10);
 assert(grown && bb_gb_mem_in_arena(grown));
 memcpy(grown, "0123456789", 10);
 grown = bb_gb_mem_realloc(grown, 5000);
 assert(grown && !memcmp(grown, "0123456789", 10) && bb_gb_mem_check());
 /* a request larger than the whole arena */
 volatile bool unwound = false;
 bb_gb_mem_frame g;
 assert(bb_gb_mem_enter(&g, false));
 if(!setjmp(g.jump))
  (void)bb_gb_mem_malloc(BYTES * 2);
 else
  unwound = true;
 bb_gb_mem_leave(&g);
 assert(unwound && bb_gb_mem_failed() && bb_gb_mem_check());
 bb_gb_mem_leave(&f);
 tracing = true;
 arena_end(&a);
 puts("allocator: double free, foreign and unaligned pointers, bad realloc end the session; list whole, live bytes kept PASS");
}

/* A core overrun that writes over the next block's header (zeros, or anything else): the next walk that steps on it, for
 * an allocation, a grow or a free that would merge with it, ends the session; nothing walks forever or trusts the header.
 * A hang fails here by the alarm. */
static void header_checks(void)
{
 enum { BYTES = 64 * 1024 };
 static const struct { const char *what; int fill; int op; } cases[] = {
  {"zeroed header, then an allocation", 0, 0}, {"0xFF header, then an allocation", 0xFF, 0},
  {"zeroed header, then a free that merges with it", 0, 1}, {"zeroed header, then a grow", 0, 2},
  {"zeroed header of the block after a freed one", 0, 3}};
 unsigned char *block = malloc(BYTES);
 assert(block);
 tracing = false;
 for(unsigned i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
  bb_gb_mem_open(block, BYTES);
  bb_gb_mem_frame f;
  assert(bb_gb_mem_enter(&f, false));
  volatile bool unwound = false;
  if(!setjmp(f.jump)) {
   unsigned char *x = bb_gb_mem_malloc(100), *y = bb_gb_mem_malloc(100), *z = bb_gb_mem_malloc(100);
   assert(x && y && z);
   if(cases[i].op == 3)
    bb_gb_mem_free(y);
   memset((cases[i].op == 3 ? z : y) - 16, cases[i].fill, 16);   /* e.g. memset(x, 0, len + 16) in the core */
   alarm(10);
   switch(cases[i].op) {
   case 0: (void)bb_gb_mem_malloc(200); break;
   case 1: bb_gb_mem_free(x); break;
   case 2: (void)bb_gb_mem_realloc(x, 4000); break;
   case 3: bb_gb_mem_free(x); break;   /* x, then the free y: the merge would rewrite z's link */
   }
  } else
   unwound = true;
  alarm(0);
  bb_gb_mem_leave(&f);
  if(!unwound || !bb_gb_mem_failed()) {
   fprintf(stderr, "allocator: %s: unwound=%d failed=%d\n", cases[i].what, unwound, bb_gb_mem_failed());
   assert(0);
  }
  bb_gb_mem_close(NULL);
 }
 free(block);
 tracing = true;
 puts("allocator: a damaged header (zeros or other bytes) ends the session at the next allocation, grow or merging free PASS");
}

/* Who gets the arena: only the core, while it runs. Frontend code in the video, audio and log callbacks allocates from the
 * system heap, even through the session allocator itself (the depth is cleared there); the core's own allocations,
 * libretro-common's included, are in the arena. */
static unsigned probes, probes_outside;
static void probe(void)
{
 probing = true;
 void *mine = malloc(64), *through = bb_gb_mem_malloc(64);
 probes++;
 probes_outside += mine && !bb_gb_mem_in_arena(mine) && through && !bb_gb_mem_in_arena(through);
 free(mine);
 bb_gb_mem_free(through);
 probing = false;
}
static bool probe_picture(const void *p, unsigned w, unsigned h, size_t pitch, enum retro_pixel_format f)
{
 probe();
 return picture(p, w, h, pitch, f);
}
static void probe_audio(const int16_t *p, size_t n) { (void)p; (void)n; probe(); }
static void probe_log(const char *line) { (void)line; probe(); }
/* The environment commands that would hand the core frontend functions, or the frontend core functions, never reach the
 * frontend (the core asks for the VFS and rumble interfaces at init and load). */
static const bb_retro_ext *real_ext;
static unsigned env_seen, env_interfaces;
static bool env_probe(unsigned cmd, void *data)
{
 env_seen++;
 env_interfaces += cmd == RETRO_ENVIRONMENT_GET_VFS_INTERFACE || cmd == RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE ||
                   cmd == RETRO_ENVIRONMENT_GET_PERF_INTERFACE || cmd == RETRO_ENVIRONMENT_SET_FRAME_TIME_CALLBACK ||
                   cmd == RETRO_ENVIRONMENT_SET_AUDIO_CALLBACK || cmd == RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK;
 return real_ext->environment && real_ext->environment(cmd, data);
}

static void scope_checks(bb_retro_desc *desc, const struct retro_game_info *dmg, const char *scratch)
{
 bb_retro_services services = {.ticks = ticks, .ticks_per_second = 1000000, .video = probe_picture, .audio = probe_audio, .log = probe_log};
 bb_gb_retro_palette(desc, 0);
 real_ext = desc->ext;
 bb_retro_ext watched = *desc->ext;
 watched.environment = env_probe;
 desc->ext = &watched;
 size_t bound = bb_gb_arena_bytes_from(dmg->data, dmg->size);
 arena_t a;
 bb_retro_host host;
 arena_begin(&a, bound);
 assert(start(&host, desc, dmg, &services) && frames(&host, 60));
 stop(&host);
 desc->ext = real_ext;
 bb_gb_mem_stats st = arena_end(&a);
 if(!env_seen || env_interfaces) {
  fprintf(stderr, "scope: %u environment calls reached the frontend, %u of them handing out interfaces\n", env_seen, env_interfaces);
  assert(0);
 }
 if(probes == 0 || probes_outside != probes || core_outside || !core_in_arena || st.failed) {
  fprintf(stderr, "scope: %u callback allocations, %u on the system heap; core %zu in the arena, %zu outside\n", probes, probes_outside,
          core_in_arena, core_outside);
  assert(0);
 }
 size_t core_allocations = core_in_arena;
 /* Outside the core (no entry), the session allocator is the system heap too. */
 arena_begin(&a, bound);
 void *outside = bb_gb_mem_malloc(32);
 assert(outside && !bb_gb_mem_in_arena(outside));
 bb_gb_mem_free(outside);
 arena_end(&a);
 printf("scope: %u frontend allocations in video, audio and log callbacks on the system heap; the core's %zu in the arena PASS\n", probes,
        core_allocations);

 /* libretro-common: a custom palette file is found, opened and read by its path, stream and VFS code. */
 char dir[600], file[700];
 snprintf(dir, sizeof(dir), "%s/palettes", scratch);
 mkdir(scratch, 0777);
 mkdir(dir, 0777);
 snprintf(file, sizeof(file), "%s/default.pal", dir);
 FILE *pal = fopen(file, "w");
 assert(pal);
 for(unsigned i = 0; i < 12; ++i)
  fprintf(pal, "%s%u=%u\n", i < 4 ? "Background" : i < 8 ? "Sprite1" : "Sprite2", i % 4, 0x102030u * (i + 1));
 assert(!fclose(pal));
 static const struct retro_variable custom[] = {{"gambatte_gb_bootloader", "disabled"}, {"gambatte_gb_colorization", "custom"}, {NULL, NULL}};
 const struct retro_variable *was = desc->variables;
 const char *was_dir = desc->system_dir;
 desc->variables = custom, desc->system_dir = scratch;
 size_t files = open_files();
 arena_begin(&a, bound);
 assert(start(&host, desc, dmg, NULL) && frames(&host, 10));
 stop(&host);
 size_t at = getline_request, common = common_in_arena;
 st = arena_end(&a);
 assert(!st.failed && st.handles_closed == 0 && open_files() == files && !core_outside);
#ifdef BB_ARENA_NAMES
 if(!common || !at) {
  fprintf(stderr, "libretro-common: %zu allocations in the arena, palette line request %zu\n", common, at);
  assert(0);
 }
#endif
 /* The same launch refused while the palette file is open: the unwind skips the core's close, the host closes it. */
 if(at) {
  arena_begin(&a, bound);
  bb_gb_mem_test_fail_at = at;
  bool opened = start(&host, desc, dmg, NULL);
  if(opened)
   stop(&host);
  st = arena_end(&a);
  assert(st.failed && st.handles_closed >= 1 && open_files() == files);
  printf("libretro-common: %zu allocations in the arena; a failure with the palette file open closes it (%u handle) PASS\n", common, st.handles_closed);
 }
 desc->variables = was, desc->system_dir = was_dir;
 bool ran;
 assert(!max_session(desc, dmg, bound, &ran).failed && ran);   /* the next launch works */
}

/* The core's own statics over many launches: each session constructs them in its arena and destroys them into it (the
 * arena is empty at the end); a session that failed skips their destructors and the next one builds them afresh. */
static void cycle(bb_retro_desc *desc, const struct retro_game_info *game, unsigned index, unsigned count)
{
 arena_t a;
 bb_retro_host host;
 size_t bound = bb_gb_arena_bytes_from(game->data, game->size);
 arena_begin(&a, bound);
 assert(start(&host, desc, game, NULL));
 bb_retro_gb.cheat_set(2, false, "010000C0");
 assert(frames(&host, 120));
 assert(pictures > 0 && host.audio_frames > 0);
 void *ram;
 size_t ram_bytes;
 bool has_ram = bb_retro_battery(&host, &ram, &ram_bytes);
 size_t state_bytes = bb_retro_gb.serialize_size();
 void *state = malloc(state_bytes);
 assert(state && state_bytes && bb_retro_state_save(&host, state, state_bytes, NULL));
 if(has_ram)
  memset(ram, (int)index + 1, ram_bytes);
 bool fail = index % 7 == 3;   /* every seventh session runs out in play */
 if(fail)
  bb_gb_mem_test_fail_at = requests_seen + 1;
 bb_state_result loaded = bb_retro_state_load(&host, state, state_bytes, true);
 if(fail && !bb_gb_mem_failed()) {   /* the state load made no request: a cheat does */
  char code[64];
  snprintf(code, sizeof(code), "01FF%04X+01FE%04X", 0xC100 + index, 0xC200 + index);
  bb_retro_gb.cheat_set(5, true, code);
 }
 assert(fail ? bb_gb_mem_failed() : loaded == BB_STATE_OK);
 free(state);
 void *current;
 size_t current_bytes;
 if(!fail) {
  assert(bb_retro_battery(&host, &current, &current_bytes) == has_ram);
  if(has_ram) {
   assert(current_bytes == ram_bytes && ram_bytes > 0);
   for(size_t i = 0; i < ram_bytes; ++i)
    assert(((unsigned char *)current)[i] == index + 1);
  }
 }
 bb_retro_gb.cheat_reset();
 stop(&host);
 assert(!bb_retro_battery(&host, &current, &ram_bytes));
 assert(!bb_retro_gb.serialize_size());
 bb_gb_mem_stats st = arena_end(&a);
 assert(st.failed == fail);
 assert(fail || (st.used == 0 && st.blocks_left == 0 && st.handles_closed == 0));
 /* Nothing a session allocated may outlive it on the system heap: the Room runs many in a row. */
 static size_t steady[8];
 size_t used = heap_in_use();
 unsigned slot = index % count;   /* each cartridge has its own steady state */
 if(index < 2 * count)
  steady[slot] = used;           /* the first round may allocate lazily */
 else if(used != steady[slot]) {
  fprintf(stderr, "cycle %u: %zu heap bytes in use, steady state %zu\n", index, used, steady[slot]);
  assert(used == steady[slot]);
 }
}

static void stream_checks(bb_retro_desc *desc, const struct retro_game_info *game)
{
 bb_gb_retro_palette(desc, 0);
 size_t bound = bb_gb_arena_bytes_from(game->data, game->size);
 arena_t a;
 bb_retro_host host;
 bool opened;
 arena_begin(&a, bound);
 assert(start(&host, desc, game, NULL) && frames(&host, 60));
 uint32_t buffered = picture_hash;
 stop(&host);
 arena_end(&a);

 /* Streamed from the file: the same game, the cartridge block taken from the arena, the family named by the loaded bytes. */
 bb_launch launch = {0};
 bb_content_id listed = {0};
 char error[96];
 assert(bb_gb_identify(game->path, NULL, &listed, error, sizeof(error)));
 memcpy(launch.id.key, listed.key, sizeof(listed.key));
 bb_gb_retro_session(&launch);
 struct retro_game_info streamed = {.path = game->path, .data = NULL, .size = game->size};
 arena_begin(&a, bound);
 opened = start(&host, desc, &streamed, NULL) && frames(&host, 60);
 uint32_t uploaded = picture_hash;
 stop(&host);
 assert(!arena_end(&a).failed);
 bb_gb_retro_session(NULL);
 assert(opened && uploaded == buffered);
 char family[BB_KEY_LEN];
 uint32_t crc;
 assert(bb_gb_storage_key(game->data, game->size, family, &crc));
 assert(!strcmp(family, launch.id.key) && crc == launch.id.crc);

 /* The file changes between the core's look at the head and its read of the body: an appended byte, a changed header
  * checksum and a changed time refuse the launch; the file is put back each time. A body byte changed in place (same size,
  * same time, head and listing key as before) is the loaded bytes: it runs, and its own digest names the family. */
 FILE *f = fopen(game->path, "rb");
 assert(f);
 unsigned char *saved = malloc(game->size);
 assert(saved && fread(saved, 1, game->size, f) == game->size);
 fclose(f);
 char copy[512];
 snprintf(copy, sizeof(copy), "%s/gb-arena-mutating.gb", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");   /* never next to the cartridge */
 size_t body_offset = 0;
 for(size_t at = 0x300; at < game->size && !body_offset; at += 7) {   /* a byte outside the listing key's windows */
  unsigned char *edit = malloc(game->size);
  assert(edit);
  memcpy(edit, saved, game->size);
  edit[at] ^= 0xff;
  char k[BB_KEY_LEN];
  if(bb_gb_key_from_bytes(edit, game->size, k) && !strcmp(k, listed.key))
   body_offset = at;
  free(edit);
 }
 struct { int kind; const char *what; bool accepted; } cases[] = {
  {MUTATE_APPEND, "appended byte", false}, {MUTATE_CHECKSUM, "header checksum", false}, {MUTATE_TIME, "changed time", false}, {MUTATE_BODY, "body byte", true}};
 for(unsigned c = 0; c < sizeof(cases) / sizeof(*cases); ++c) {
  if(cases[c].kind == MUTATE_BODY && !body_offset)
   continue;
  f = fopen(copy, "wb");
  assert(f && fwrite(saved, 1, game->size, f) == game->size);
  fclose(f);
  struct stat st;
  assert(!stat(copy, &st));
  struct utimbuf old = {st.st_atime, st.st_mtime - 100};   /* an old file: a later change is another second */
  assert(!utime(copy, &old));
  bb_content_id again = {0};
  assert(bb_gb_identify(copy, NULL, &again, error, sizeof(error)));
  bb_launch pretend = {0};
  memcpy(pretend.id.key, again.key, sizeof(again.key));
  bb_gb_retro_session(&pretend);
  mutate_path = copy;
  mutation = cases[c].kind;
  mutate_at_bytes = game->size;
  mutate_body_offset = body_offset;
  struct retro_game_info mutated = {.path = copy, .data = NULL, .size = game->size};
  arena_begin(&a, bound);
  opened = start(&host, desc, &mutated, NULL);
  if(opened)
   stop(&host);
  arena_end(&a);
  mutation = MUTATE_NONE;
  if(opened != cases[c].accepted) {
   fprintf(stderr, "a launch with a %s was %s\n", cases[c].what, opened ? "accepted" : "refused");
   assert(0);
  }
  if(cases[c].accepted) {
   unsigned char *edit = malloc(game->size);
   assert(edit);
   memcpy(edit, saved, game->size);
   edit[body_offset] ^= 0xff;
   char family_edit[BB_KEY_LEN];
   assert(bb_gb_storage_key(edit, game->size, family_edit, NULL) && !strcmp(family_edit, pretend.id.key) && strcmp(family_edit, family));
   free(edit);
  }
  bb_gb_retro_session(NULL);
  unlink(copy);
 }
 free(saved);

 /* A file swapped since it was listed (other listing key) does not start. */
 memcpy(launch.id.key, "GB-NOTTHISONE", 14);
 bb_gb_retro_session(&launch);
 arena_begin(&a, bound);
 opened = start(&host, desc, &streamed, NULL);
 if(opened)
  stop(&host);
 arena_end(&a);
 assert(!opened);
 bb_gb_retro_session(NULL);
}

static uint32_t look(bb_retro_desc *desc, const struct retro_game_info *game, unsigned palette)
{
 const bb_retro_services services = {.ticks = ticks, .ticks_per_second = 1000000,
                                    .video = picture};
 bb_retro_host host;
 reset_arena();
 claimed = true;
 now = pictures = 0;
 bb_gb_retro_palette(desc, palette);
 assert(bb_retro_open(&host, desc, &services, game));
 for(unsigned frame = 0; frame < 60; ++frame) {
  now = host.clock.next;
  assert(bb_retro_step(&host, 0));
  bb_retro_pace(&host);
 }
 uint32_t hash = picture_hash;
 bb_retro_close(&host);
 claimed = false;
 return hash;
}

/* The restored clock is the one the game reads: a halted clock with the day carry, a plain halted one, and
 * a HuC3 block that must come back exactly. The fixture cartridge copies its latched registers to battery RAM. */
typedef struct {uint64_t base, halt; unsigned char dh, dl, h, m, s, latch, pad[2];} clock_block;

static void clock_session(bb_retro_desc *desc, const struct retro_game_info *game, const clock_block *in,
                          unsigned char *registers, clock_block *out, bool reset)
{
 const bb_retro_services services = {.ticks = ticks, .ticks_per_second = 1000000, .video = picture};
 bb_retro_host host;
 reset_arena();
 claimed = true;
 now = pictures = 0;
 bb_gb_retro_palette(desc, 0);
 assert(bb_retro_open(&host, desc, &services, game));
 assert(bb_retro_rtc_size(&host) == sizeof(*in));
 assert(bb_retro_rtc_set(&host, in, sizeof(*in)));
 for(unsigned frame = 0; frame < 30; ++frame) {
  now = host.clock.next;
  assert(bb_retro_step(&host, 0));
  bb_retro_pace(&host);
 }
 if(reset) {   /* "Reset game" keeps the battery's clock */
  clock_block before, kept;
  assert(bb_retro_rtc_get(&host, &before, sizeof(before)));
  bb_retro_gb.reset();
  assert(bb_retro_rtc_get(&host, &kept, sizeof(kept)) && !memcmp(&kept, &before, sizeof(kept)));
 }
 void *ram;
 size_t ram_bytes;
 if(registers && bb_retro_battery(&host, &ram, &ram_bytes))
  memcpy(registers, ram, 5);
 assert(bb_retro_rtc_get(&host, out, sizeof(*out)));
 bb_retro_close(&host);
 claimed = false;
}

static void clock_checks(bb_retro_desc *desc, const struct retro_game_info *mbc3, const struct retro_game_info *huc3)
{
 unsigned char r[5];
 clock_block out;
 /* Halted at 3 days 4:05:06 after the base: the registers read exactly that and the halt flag stays. */
 clock_block halted = {.base = 1000000, .halt = 1000000 + 3 * 86400 + 4 * 3600 + 5 * 60 + 6, .dh = 0x40};
 clock_session(desc, mbc3, &halted, r, &out, false);
 clock_session(desc, mbc3, &halted, r, &out, true);
 assert(r[0] == 6 && r[4] == 0x40);
 assert(r[0] == 6 && r[1] == 5 && r[2] == 4 && r[3] == 3 && r[4] == 0x40);
 assert(out.dh & 0x40 && out.halt == halted.halt && out.base == halted.base);
 /* The day carry survives a cold start and the ninth day bit is derived: 300 days, halted, carry set. */
 clock_block carry = {.base = 5000, .halt = 5000 + 300ull * 86400 + 61, .dh = 0xC0};
 clock_session(desc, mbc3, &carry, r, &out, false);
 assert(r[0] == 1 && r[1] == 1 && r[2] == 0 && r[3] == 300 % 256 && r[4] == 0xC1);
 assert((out.dh & 0xC0) == 0xC0);
 /* A running clock keeps its base time and does not report halted. */
 clock_block running = {.base = (uint64_t)time(NULL) - 90061};
 clock_session(desc, mbc3, &running, r, &out, false);
 assert(!(r[4] & 0x40) && r[3] == 1 && r[2] == 1 && r[1] == 1 && r[0] < 10 && out.base == running.base);
 /* HuC3: base and halt time, the halted flag and the latched value come back as written. */
 clock_block chip = {.base = 777000, .halt = 777000 + 5000, .dh = 0};
 memcpy((unsigned char *)&chip + 16, (unsigned char[]){0x34, 0x12, 0, 0, 1, 0, 0, 0}, 8);
 clock_session(desc, huc3, &chip, NULL, &out, true);
 assert(!memcmp(&out, &chip, sizeof(chip)));
}

/* The launcher lists exactly what the core loads: every header type byte, and a scrambled Sachen MMC1 header. */
static bool core_loads(bb_retro_desc *desc, unsigned char *rom, size_t size)
{
 const bb_retro_services services = {.ticks = ticks, .ticks_per_second = 1000000, .video = picture};
 const struct retro_game_info game = {.path = "fixture.gb", .data = rom, .size = size};
 bb_retro_host host;
 reset_arena();
 claimed = true;
 now = pictures = 0;
 bb_gb_retro_palette(desc, 0);
 bool ok = bb_retro_open(&host, desc, &services, &game);
 if(ok)
  bb_retro_close(&host);
 claimed = false;
 return ok;
}

static void fix_checksum(unsigned char *rom)
{
 unsigned char sum = 0;
 for(unsigned i = 0x134; i < 0x14d; ++i)
  sum = (unsigned char)(sum - rom[i] - 1);
 rom[0x14d] = sum;
}

static void support_checks(bb_retro_desc *desc)
{
 enum { SIZE = 32 * 1024 };
 static unsigned char rom[SIZE];
 unsigned accepted = 0;
 for(unsigned type = 0; type < 256; ++type) {
  memset(rom, 0, sizeof(rom));
  memcpy(rom + 0x134, "BB TYPE", 7);
  rom[0x147] = (unsigned char)type;
  fix_checksum(rom);
  bool listed = bb_gb_accepts(rom, SIZE), loads = core_loads(desc, rom, SIZE);
  if(listed != loads)
   fprintf(stderr, "type %02x: launcher %d, core %d\n", type, listed, loads);
  assert(listed == loads);
  accepted += listed;
 }
 assert(accepted == 22);
 /* A Sachen MMC1 dump: no Nintendo logo, the scrambled logo at 0x184 summing to the detector's constant, and a
  * header whose checksum and type mean nothing. 48 bytes at the scrambled offsets sum to 5542 = 48 * 115 + 22. */
 memset(rom, 0, sizeof(rom));
 for(unsigned i = 0; i < 0x30; ++i) {
  unsigned a = 0x184 + i;
  unsigned s = (a & ~0x53u) | ((a >> 6) & 1) | ((a >> 3) & 2) | ((a << 3) & 0x10) | ((a << 6) & 0x40);
  rom[s] = (unsigned char)(115 + (i < 22));
 }
 assert(bb_gb_accepts(rom, SIZE) && core_loads(desc, rom, SIZE));
 rom[0x184] ^= 0x01;   /* a different sum: neither listed nor loaded as Sachen (its other header bytes are zero) */
 assert(!bb_gb_accepts(rom, SIZE));
}

int main(int argc, char **argv)
{
 assert(argc >= 3 && (uintptr_t)gb_bss_end - (uintptr_t)gb_bss_begin > 8192);
 assert((uintptr_t)__bb_gb_init_end > (uintptr_t)__bb_gb_init_start);
 assert((uintptr_t)__bb_gb_fini_end > (uintptr_t)__bb_gb_fini_start);
 const char *clock_path = NULL, *huc3_path = NULL;
 while(argc > 3 && (!strncmp(argv[argc - 1], "clock=", 6) || !strncmp(argv[argc - 1], "huc3=", 5))) {
  if(!strncmp(argv[argc - 1], "clock=", 6))
   clock_path = argv[argc - 1] + 6;
  else
   huc3_path = argv[argc - 1] + 5;
  argc--;
 }
 unsigned count = (unsigned)argc - 1;
 struct retro_game_info *game = calloc(count, sizeof(*game));
 assert(game);
 for(unsigned i = 0; i < count; ++i)
  game[i] = read_cartridge(argv[i + 1]);
 bb_retro_desc desc = {.system = &bb_system_gb};
 bb_gb_retro_config(&desc, &bb_retro_gb);
 /* Original Game Boy games: black and white by default, colored on request;
  * Game Boy Color cartridges keep their own colors whatever the choice. */
 uint32_t dmg[BB_GB_PALETTES], gbc[BB_GB_PALETTES];
 for(unsigned look_id = 0; look_id < BB_GB_PALETTES; ++look_id) {
  dmg[look_id] = look(&desc, &game[0], look_id);
  if(look_id == 0)
   assert(picture_gray);
  else
   assert(!picture_gray);
  gbc[look_id] = look(&desc, &game[1 % count], look_id);
 }
 assert(dmg[0] != dmg[1] && dmg[0] != dmg[2] && dmg[1] != dmg[2]);
 for(unsigned a = 0; a < BB_GB_PALETTES; ++a)
  for(unsigned b = a + 1; b < BB_GB_PALETTES; ++b)
   assert(dmg[a] != dmg[b]);
 assert(count < 2 || (gbc[0] == gbc[1] && gbc[1] == gbc[2]));
 for(unsigned look_id = 1; look_id < BB_GB_PALETTES; ++look_id)
  assert(count < 2 || gbc[look_id] == gbc[0]);
 /* Out-of-range palette indices must clamp to Gray (index 0). */
 {
  const struct retro_variable *prev = NULL;
  bb_gb_retro_palette(&desc, 0);
  prev = desc.variables;
  char expected[4][2][64];
  unsigned nvars = 0;
  for(unsigned i = 0; prev[i].key && i < 4; ++i) {
   snprintf(expected[i][0], sizeof(expected[i][0]), "%s", prev[i].key);
   snprintf(expected[i][1], sizeof(expected[i][1]), "%s", prev[i].value);
   nvars++;
  }
  bb_gb_retro_palette(&desc, BB_GB_PALETTES);
  for(unsigned i = 0; i < nvars; ++i)
   assert(desc.variables[i].key && !strcmp(desc.variables[i].key, expected[i][0]) &&
          desc.variables[i].value && !strcmp(desc.variables[i].value, expected[i][1]));
  assert(!desc.variables[nvars].key);
  bb_gb_retro_palette(&desc, 999u);
  for(unsigned i = 0; i < nvars; ++i)
   assert(desc.variables[i].key && !strcmp(desc.variables[i].key, expected[i][0]) &&
          desc.variables[i].value && !strcmp(desc.variables[i].value, expected[i][1]));
  assert(!desc.variables[nvars].key);
 }
 /* Verify indices 0..2 retain exact backward-compatible option keys/values. */
 {
  const char *const expected_colorization[3] = {"custom", "internal", "internal"};
  const char *const expected_internal[3] = {NULL, "GB - DMG", "GB - Pocket"};
  for(unsigned look_id = 0; look_id < 3; ++look_id) {
   const char *col = NULL, *pal = NULL;
   bb_gb_retro_palette(&desc, look_id);
   for(const struct retro_variable *v = desc.variables; v->key; ++v) {
    if(!strcmp(v->key, "gambatte_gb_colorization"))
     col = v->value;
    else if(!strcmp(v->key, "gambatte_gb_internal_palette"))
     pal = v->value;
   }
   assert(col && !strcmp(col, expected_colorization[look_id]));
   if(expected_internal[look_id])
    assert(pal && !strcmp(pal, expected_internal[look_id]));
   else
    assert(!pal);
  }
 }
 support_checks(&desc);
 /* The bound leaves out frame blending (its buffers are not in the accounting): no option table BreadBox passes sets it. */
 for(unsigned look_id = 0; look_id < BB_GB_PALETTES; ++look_id) {
  bb_gb_retro_palette(&desc, look_id);
  for(const struct retro_variable *v = desc.variables; v->key; ++v)
   assert(strcmp(v->key, "gambatte_mix_frames"));
 }
 if(getenv("BB_GB_MEM_INVENTORY"))
  assert((inventory = fopen(getenv("BB_GB_MEM_INVENTORY"), "w")));
 free_checks();
 header_checks();
 for(unsigned i = 0; i < count; ++i) {
  bound_checks(&desc, &game[i]);
  if(inventory)
   continue;   /* the inventory run only measures */
  load_exhaustion(&desc, &game[i]);
  run_exhaustion(&desc, &game[i]);
  stream_checks(&desc, &game[i]);
 }
 if(inventory) {
  fclose(inventory);
  for(unsigned i = 0; i < count; ++i)
   free((void *)game[i].data);
  free(game);
  puts("Gambatte arena: inventory written");
  return 0;
 }
 char scratch[512];
 snprintf(scratch, sizeof(scratch), "%s/gb-arena-system", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
 scope_checks(&desc, &game[0], scratch);
 if(clock_path && huc3_path) {
  struct retro_game_info c = read_cartridge(clock_path), h = read_cartridge(huc3_path);
  clock_checks(&desc, &c, &h);
  free((void *)c.data);
  free((void *)h.data);
 }
 bb_gb_retro_palette(&desc, 0);
 for(unsigned i = 0; i < 50; ++i)
  cycle(&desc, &game[i % count], i, count);
 for(unsigned i = 0; i < count; ++i)
  free((void *)game[i].data);
 free(game);
 puts("Gambatte arena: 50 constructor/load/restore/unload/destructor cycles PASS");
}
