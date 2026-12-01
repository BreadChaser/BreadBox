/* The Game Boy core's session arena (see gb_mem.h). GPL-2.0-or-later.
 *
 * A first-fit list of 16-byte-aligned blocks in address order, each with a 16-byte header: its size (header included),
 * the size of the block before it, its state (live or free) and a seal over all of these and its own address. A free or
 * realloc is honored only for a pointer that lies in the arena, on a 16-byte boundary, whose header is live and sealed
 * AND that the walk from the arena's start reaches as a block: a double free, a pointer into the middle of a block or a
 * stale pointer ends the session instead of touching the list. The core allocates a few hundred blocks at load and
 * hardly any in play, so the walk costs nothing that matters. */
#include "gb_mem.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "cold_code.h"

/* A Game Boy file: all of it goes to the layout's gaps (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;

#ifdef __3DS__
#include <3ds.h>
static inline uintptr_t thread_token(void) { return (uintptr_t)getThreadLocalStorage(); }
#else
#include <pthread.h>
static inline uintptr_t thread_token(void) { return (uintptr_t)pthread_self(); }
#endif

typedef struct { uint32_t size, prev, state, seal; } block;
enum { HEAD = sizeof(block), ALIGN = 16, LIVE = 0x4C495645u, FREE = 0x46524545u, NO_CALLBACK = ~0u };
_Static_assert(sizeof(block) == ALIGN, "one header is one alignment unit");

static struct {
 unsigned char *base, *end;
 size_t used, peak, largest, requests, blocks;
 bool failed;
 const char *reason;
 size_t failed_request, failed_used;
 unsigned depth;            /* > 0: the core's thread is executing core code */
 uintptr_t thread;          /* the thread that entered the core (valid while top != NULL) */
 bb_gb_mem_frame *top;      /* the innermost entry: where an unwind lands */
 uint32_t salt;
 uint32_t refused_cheats;
} s BB_SESSION_BSS;   /* session-only: at the end of the core's arena slot, zeroed by every claim */
static uint32_t sessions BB_LATE_BSS;

/* What the core opened through the renamed calls: closed by the host if the core did not (an unwind skips its own close). */
enum { H_NONE, H_FILE, H_FD, H_DIR, H_LINEAR, HANDLES = 16 };
static struct { int kind; void *p; int fd; } handles[HANDLES] BB_SESSION_BSS;

static inline uint32_t seal_of(const block *b)
{
 return ((uint32_t)(uintptr_t)b * 2654435761u) ^ b->size ^ (b->prev << 7) ^ b->state ^ s.salt;
}
static inline void reseal(block *b) { b->seal = seal_of(b); }
static inline block *next_of(block *b) { return (block *)((unsigned char *)b + b->size); }
static inline bool in_arena(const void *p) { return s.base && (const unsigned char *)p >= s.base && (const unsigned char *)p < s.end; }

/* Only the core's thread, inside the core, unwinds; anywhere else a failure is recorded and the request answered. */
BB_MENU_CODE static void unwind(void)
{
 if(s.depth && s.top && thread_token() == s.thread)
  longjmp(s.top->jump, 1);
}

BB_MENU_CODE void bb_gb_mem_fail(const char *reason, size_t request)
{
 if(!s.failed) {
  s.failed = true;
  s.reason = reason;
  s.failed_request = request;
  s.failed_used = s.used;
 }
 unwind();
}

BB_MENU_CODE bool bb_gb_mem_failed(void) { return s.failed; }

/* The C++ library's error helpers, renamed (a length over max_size(), an out-of-range substr): they may not return. Core
 * code runs only inside an entry wrapper, so the unwind always lands; the abort is the broken-invariant last resort. */
BB_MENU_CODE __attribute__((noreturn)) static void library_error(const char *what)
{
 bb_gb_mem_fail(what, 0);
 abort();
}
BB_MENU_CODE void bb_gb_mem_throw_bad_alloc(void) { library_error("std::bad_alloc in the core"); }
BB_MENU_CODE void bb_gb_mem_throw_bad_array_new_length(void) { library_error("std::bad_array_new_length in the core"); }
BB_MENU_CODE void bb_gb_mem_throw_length_error(const char *what) { (void)what; library_error("std::length_error in the core"); }
BB_MENU_CODE void bb_gb_mem_throw_out_of_range_fmt(const char *what, ...) { (void)what; library_error("std::out_of_range in the core"); }
BB_MENU_CODE void bb_gb_mem_throw_out_of_range(const char *what) { (void)what; library_error("std::out_of_range in the core"); }
BB_MENU_CODE void bb_gb_mem_throw_logic_error(const char *what) { (void)what; library_error("std::logic_error in the core"); }
BB_MENU_CODE void bb_gb_mem_throw_invalid_argument(const char *what) { (void)what; library_error("std::invalid_argument in the core"); }
BB_MENU_CODE void bb_gb_mem_pure_virtual(void) { library_error("a pure virtual call in the core"); }
BB_MENU_CODE bool bb_gb_mem_in_arena(const void *p) { return in_arena(p); }

BB_MENU_CODE void bb_gb_mem_open(void *base, size_t bytes)
{
 memset(&s, 0, sizeof(s));
 s.salt = 0x9E3779B9u ^ (uint32_t)(uintptr_t)base ^ (++sessions * 0x85EBCA6Bu);
 if(!base)
  return;
 uintptr_t start = ((uintptr_t)base + ALIGN - 1) & ~(uintptr_t)(ALIGN - 1);
 size_t lost = start - (uintptr_t)base;
 if(bytes < lost + 2 * HEAD || bytes - lost > 0xFFFFFFF0u)
  return;
 bytes = (bytes - lost) & ~(size_t)(ALIGN - 1);
 s.base = (unsigned char *)start, s.end = s.base + bytes;
 block *first = (block *)s.base;
 *first = (block){.size = (uint32_t)bytes, .prev = 0, .state = FREE};
 reseal(first);
}

/* A header that can be trusted: sealed, a whole number of units, inside the arena, live or free. Every walk checks every
 * header it steps over, so a header the core overwrote (zeros, say) ends the session instead of a walk that never moves on;
 * and each step moves forward by at least one unit, so no list, however damaged, is walked forever. */
static inline bool sound(const block *b)
{
 return b->seal == seal_of(b) && b->size >= HEAD && b->size % ALIGN == 0 &&
        b->size <= (size_t)(s.end - (const unsigned char *)b) && (b->state == LIVE || b->state == FREE);
}

/* The walk from the start reaches b as a block (and every header on the way is sound). */
BB_MENU_CODE static bool reachable(const block *b)
{
 for(block *at = (block *)s.base; (unsigned char *)at < s.end; at = next_of(at)) {
  if(!sound(at))
   return false;
  if(at == b)
   return true;
 }
 return false;
}

BB_MENU_CODE static block *live_block(const void *p)
{
 if(((uintptr_t)p - (uintptr_t)s.base) % ALIGN || (const unsigned char *)p < s.base + HEAD)
  return NULL;
 block *b = (block *)((unsigned char *)p - HEAD);
 return b->state == LIVE && b->seal == seal_of(b) && reachable(b) ? b : NULL;
}

BB_MENU_CODE static void set_prev_of_next(block *b)
{
 block *n = next_of(b);
 if((unsigned char *)n < s.end) {
  n->prev = b->size;
  reseal(n);
 }
}

/* Make b exactly need bytes (it has at least need), the rest a free block of its own. */
BB_MENU_CODE static void split(block *b, size_t need)
{
 if(b->size - need < HEAD + ALIGN)
  return;
 block *rest = (block *)((unsigned char *)b + need);
 *rest = (block){.size = b->size - (uint32_t)need, .prev = (uint32_t)need, .state = FREE};
 reseal(rest);
 b->size = (uint32_t)need;
 reseal(b);
 set_prev_of_next(rest);
}

/* keep: bytes that must stay free in the whole arena after this request (a cheat's headroom). *damaged: a header on the way
 * could not be trusted (the caller ends the session). */
BB_MENU_CODE static void *take(size_t n, size_t keep, bool *damaged)
{
 size_t total = (size_t)(s.end - s.base);
 if(n > total)
  return NULL;
 size_t need = ((n ? n : 1) + ALIGN - 1) / ALIGN * ALIGN + HEAD;
 if(keep && s.used + need + keep > total)
  return NULL;
 for(block *b = (block *)s.base; (unsigned char *)b < s.end; b = next_of(b)) {
  if(!sound(b)) {
   *damaged = true;
   return NULL;
  }
  if(b->state != FREE || b->size < need)
   continue;
  block *after = next_of(b);   /* a split rewrites the next header's link: it must be sound too */
  if((unsigned char *)after < s.end && !sound(after)) {
   *damaged = true;
   return NULL;
  }
  split(b, need);
  b->state = LIVE;
  reseal(b);
  s.used += b->size;
  s.blocks++;
  if(s.used > s.peak)
   s.peak = s.used;
  return (unsigned char *)b + HEAD;
 }
 return NULL;
}

BB_MENU_CODE static void give(block *b)
{
 /* The headers a merge reads or rewrites after b, checked before anything changes (the ones before b: the caller's walk). */
 block *after = next_of(b);
 bool bad = (unsigned char *)after < s.end && !sound(after);
 if(!bad && (unsigned char *)after < s.end && after->state == FREE) {
  block *beyond = next_of(after);
  bad = (unsigned char *)beyond < s.end && !sound(beyond);
 }
 if(bad) {
  bb_gb_mem_fail("a damaged block header", 0);
  return;
 }
 s.used -= b->size;
 s.blocks--;
 b->state = FREE;
 block *n = next_of(b);
 if((unsigned char *)n < s.end && n->state == FREE) {   /* merge forward */
  b->size += n->size;
  n->state = n->seal = 0;
 }
 if(b->prev) {   /* merge backward */
  block *p = (block *)((unsigned char *)b - b->prev);
  if(p->state == FREE) {
   p->size += b->size;
   b->state = b->seal = 0;
   b = p;
  }
 }
 reseal(b);
 set_prev_of_next(b);
}

BB_MENU_CODE static void trace(void *p, size_t n, int event, void *caller)
{
 if(bb_gb_mem_trace)
  bb_gb_mem_trace(p, n, event, caller);
}

/* To the arena only while the core's thread runs core code; otherwise the system heap. */
static inline bool routed(void) { return s.base && s.depth && thread_token() == s.thread; }

#ifdef BB_GB_MEM_TEST
size_t bb_gb_mem_test_fail_at;
#define REFUSED_FOR_TEST() (bb_gb_mem_test_fail_at && s.requests == bb_gb_mem_test_fail_at)
#else
#define REFUSED_FOR_TEST() false
#endif

BB_MENU_CODE static void *get(size_t n, void *caller)
{
 s.requests++;
 if(n > s.largest)
  s.largest = n;
 void *p;
 if(routed()) {
  bool soft = s.top && s.top->soft, damaged = false;
  p = REFUSED_FOR_TEST() ? NULL : take(n, soft ? BB_GB_MEM_CHEAT_HEADROOM : 0, &damaged);
  if(!p && damaged)
   bb_gb_mem_fail("a damaged block header", n);
  else if(!p && soft) {
   s.top->refused = true;   /* the cheat entry rolls the cheat back; the arena and the session are as they were */
   longjmp(s.top->jump, 1);
  } else if(!p)
   bb_gb_mem_fail("the arena is full", n);   /* does not return inside the core */
 } else {
  p = malloc(n ? n : 1);
  if(!p)
   bb_gb_mem_fail("the heap is full", n);
 }
 if(p)
  trace(p, n, 1, caller);
 return p;   /* NULL only outside the core (no entry to unwind to): never reached by core code */
}

BB_MENU_CODE static void put(void *p, void *caller)
{
 if(!p)
  return;
 if(!in_arena(p)) {
  trace(p, 0, 0, caller);
  free(p);
  return;
 }
 block *b = live_block(p);
 if(!b) {
  bb_gb_mem_fail("a free of a pointer that is not a live block", 0);
  return;   /* outside the core: recorded, the list untouched */
 }
 trace(p, 0, 0, caller);
 give(b);
}

BB_MENU_CODE void *bb_gb_mem_malloc(size_t n) { return get(n, __builtin_return_address(0)); }
BB_MENU_CODE void bb_gb_mem_free(void *p) { put(p, __builtin_return_address(0)); }
/* operator new and delete in every form the core uses (core_memory.py names them); none returns NULL inside the core. */
BB_MENU_CODE void *bb_gb_mem_new(size_t n) { return get(n, __builtin_return_address(0)); }
BB_MENU_CODE void *bb_gb_mem_new_array(size_t n) { return get(n, __builtin_return_address(0)); }
BB_MENU_CODE void *bb_gb_mem_new_nothrow(size_t n, const void *tag) { (void)tag; return get(n, __builtin_return_address(0)); }
BB_MENU_CODE void *bb_gb_mem_new_array_nothrow(size_t n, const void *tag) { (void)tag; return get(n, __builtin_return_address(0)); }
BB_MENU_CODE void bb_gb_mem_delete(void *p) { put(p, __builtin_return_address(0)); }
BB_MENU_CODE void bb_gb_mem_delete_array(void *p) { put(p, __builtin_return_address(0)); }
BB_MENU_CODE void bb_gb_mem_delete_sized(void *p, size_t n) { (void)n; put(p, __builtin_return_address(0)); }
BB_MENU_CODE void bb_gb_mem_delete_array_sized(void *p, size_t n) { (void)n; put(p, __builtin_return_address(0)); }
BB_MENU_CODE void bb_gb_mem_delete_nothrow(void *p, const void *tag) { (void)tag; put(p, __builtin_return_address(0)); }
BB_MENU_CODE void bb_gb_mem_delete_array_nothrow(void *p, const void *tag) { (void)tag; put(p, __builtin_return_address(0)); }

BB_MENU_CODE void *bb_gb_mem_calloc(size_t count, size_t size)
{
 if(size && count > (size_t)-1 / size) {
  bb_gb_mem_fail("a calloc that overflows", (size_t)-1);
  return NULL;
 }
 void *p = get(count * size, __builtin_return_address(0));
 if(p)
  memset(p, 0, count * size);
 return p;
}

BB_MENU_CODE char *bb_gb_mem_strdup(const char *text)
{
 size_t n = strlen(text) + 1;
 char *p = get(n, __builtin_return_address(0));
 if(p)
  memcpy(p, text, n);
 return p;
}

BB_MENU_CODE void *bb_gb_mem_realloc(void *p, size_t n)
{
 void *caller = __builtin_return_address(0);
 if(!p)
  return get(n, caller);
 if(!in_arena(p)) {
  trace(p, 0, 0, caller);
  void *q = realloc(p, n ? n : 1);
  if(!q) {
   trace(p, 0, 1, caller);   /* realloc failed: the old block is still live */
   bb_gb_mem_fail("the heap is full", n);
  } else
   trace(q, n, 1, caller);
  return q;
 }
 block *b = live_block(p);
 if(!b) {
  bb_gb_mem_fail("a realloc of a pointer that is not a live block", n);
  return NULL;
 }
 size_t have = b->size - HEAD;
 if(n <= have)
  return p;
 void *q = get(n, caller);
 if(!q)
  return NULL;   /* outside the core only; the old block stays valid */
 memcpy(q, p, have);
 trace(p, 0, 0, caller);
 give(b);
 return q;
}

/* ---- what the core opens ---- */
BB_MENU_CODE static int slot_for(int kind, void *p, int fd)
{
 for(int i = 0; i < HANDLES; ++i)
  if(handles[i].kind == kind && (kind == H_FD ? handles[i].fd == fd : handles[i].p == p))
   return i;
 return -1;
}

BB_MENU_CODE static void forget(int kind, void *p, int fd)
{
 int i = slot_for(kind, p, fd);
 if(i >= 0)
  handles[i].kind = H_NONE;
}

BB_MENU_CODE static bool room(void)
{
 if(slot_for(H_NONE, NULL, 0) >= 0)
  return true;
 errno = EMFILE;
 return false;
}

BB_MENU_CODE static void keep(int kind, void *p, int fd)
{
 int i = slot_for(H_NONE, NULL, 0);
 if(i >= 0)
  handles[i].kind = kind, handles[i].p = p, handles[i].fd = fd;
}

BB_MENU_CODE FILE *bb_gb_mem_fopen(const char *path, const char *mode)
{
 FILE *f = room() ? fopen(path, mode) : NULL;
 if(f)
  keep(H_FILE, f, -1);
 return f;
}

BB_MENU_CODE int bb_gb_mem_fclose(FILE *f)
{
 forget(H_FILE, f, -1);
 return fclose(f);
}

BB_MENU_CODE int bb_gb_mem_open_fd(const char *path, int flags, ...)
{
 int mode = 0;
 if(flags & O_CREAT) {
  va_list ap;
  va_start(ap, flags);
  mode = va_arg(ap, int);
  va_end(ap);
 }
 int fd = room() ? open(path, flags, mode) : -1;
 if(fd >= 0)
  keep(H_FD, NULL, fd);
 return fd;
}

BB_MENU_CODE int bb_gb_mem_close_fd(int fd)
{
 forget(H_FD, NULL, fd);
 return close(fd);
}

BB_MENU_CODE DIR *bb_gb_mem_opendir(const char *path)
{
 DIR *d = room() ? opendir(path) : NULL;
 if(d)
  keep(H_DIR, d, -1);
 return d;
}

BB_MENU_CODE int bb_gb_mem_closedir(DIR *d)
{
 forget(H_DIR, d, -1);
 return closedir(d);
}

#ifdef __3DS__
/* The core's picture buffer (libretro.cpp, 3DS build): linear memory, tracked like a file. */
BB_MENU_CODE void *bb_gb_mem_linear_align(size_t size, size_t alignment)
{
 void *p = room() ? linearMemAlign(size, alignment) : NULL;
 if(!p) {
  bb_gb_mem_fail("linear memory is full", size);
  return NULL;
 }
 keep(H_LINEAR, p, -1);
 return p;
}

BB_MENU_CODE void bb_gb_mem_linear_free(void *p)
{
 if(!p)
  return;
 forget(H_LINEAR, p, -1);
 linearFree(p);
}
#endif

BB_MENU_CODE static unsigned close_handles(void)
{
 unsigned closed = 0;
 for(int i = 0; i < HANDLES; ++i) {
  switch(handles[i].kind) {
  case H_FILE: fclose(handles[i].p); break;
  case H_FD: close(handles[i].fd); break;
  case H_DIR: closedir(handles[i].p); break;
#ifdef __3DS__
  case H_LINEAR: linearFree(handles[i].p); break;
#endif
  default: continue;
  }
  handles[i].kind = H_NONE;
  closed++;
 }
 return closed;
}

/* ---- the entry wrappers ---- */
BB_MENU_CODE bool bb_gb_mem_enter(bb_gb_mem_frame *f, bool accessor)
{
 if(s.failed && !accessor)
  return false;
 uintptr_t me = thread_token();
 if(s.top && me != s.thread)
  return false;   /* another thread is inside the core, or in a callback from it */
 s.thread = me;
 f->soft = f->refused = false;
 f->outer = s.top, f->depth = s.depth;
 s.top = f;
 s.depth++;
 return true;
}

BB_MENU_CODE bool bb_gb_mem_enter_soft(bb_gb_mem_frame *f)
{
 if(!bb_gb_mem_enter(f, false))
  return false;
 f->soft = true;
 return true;
}

BB_MENU_CODE void bb_gb_mem_refuse_cheat(unsigned index)
{
 if(index < 32)
  s.refused_cheats |= 1u << index;
}

BB_MENU_CODE uint32_t bb_gb_mem_take_refused_cheats(void)
{
 uint32_t refused = s.refused_cheats;
 s.refused_cheats = 0;
 return refused;
}

BB_MENU_CODE void bb_gb_mem_leave(bb_gb_mem_frame *f)
{
 s.top = f->outer;
 s.depth = f->depth;
}

BB_MENU_CODE unsigned bb_gb_mem_callback_begin(void)
{
 if(!s.depth || thread_token() != s.thread)
  return NO_CALLBACK;
 unsigned depth = s.depth;
 s.depth = 0;
 return depth;
}

BB_MENU_CODE void bb_gb_mem_callback_end(unsigned depth)
{
 if(depth == NO_CALLBACK)
  return;
 s.depth = depth;
 if(s.failed)
  unwind();   /* a nested entry failed while the frontend had the stack: leave the core now */
}

BB_MENU_CODE bool bb_gb_mem_check(void)
{
 if(!s.base)
  return true;
 size_t used = 0, blocks = 0;
 uint32_t prev = 0;
 bool free_before = false;
 for(block *b = (block *)s.base; (unsigned char *)b < s.end; b = next_of(b)) {
  if(b->seal != seal_of(b) || b->size < HEAD || b->size % ALIGN || b->size > (size_t)(s.end - (unsigned char *)b) || b->prev != prev)
   return false;
  if(b->state == LIVE)
   used += b->size, blocks++, free_before = false;
  else if(b->state == FREE) {
   if(free_before)
    return false;   /* two free neighbours were not merged */
   free_before = true;
  } else
   return false;
  prev = b->size;
 }
 return used == s.used && blocks == s.blocks;
}

BB_MENU_CODE void bb_gb_mem_close(bb_gb_mem_stats *out)
{
 bb_gb_mem_stats st = {
  .arena = (size_t)(s.end - s.base), .peak = s.peak, .used = s.used, .largest = s.largest, .requests = s.requests,
  .blocks_left = s.blocks, .failed_request = s.failed_request, .failed_used = s.failed_used, .failed = s.failed,
  .reason = s.reason};
 st.handles_closed = close_handles();   /* before the block is given back: a stream's buffer may be in it */
 if(out)
  *out = st;
 uint32_t salt = s.salt;
 memset(&s, 0, sizeof(s));
 s.salt = salt;
}
