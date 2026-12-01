/* The Game Boy core's memory: one session arena, scoped to execution inside the core. GPL-2.0-or-later.
 *
 * Who: the build renames every allocation and file call the core's objects make (malloc family, strdup, operator
 * new/delete in all forms, fopen/fclose, open/close, opendir/closedir, linearMemAlign/linearFree) to the bb_gb_mem_*
 * functions below (tools/build/core_memory.py, for core-blob.py and the host tests alike); nothing else in the app is
 * changed. When: the generated entry wrappers (retro-bindings.py --session-memory) raise a depth counter around every
 * call into the core and clear it around every call from the core back into the frontend, on the core's thread only;
 * only at depth > 0 on that thread does a request go to the arena, otherwise to the system heap.
 *
 * Failure never returns NULL and never aborts: a request the arena cannot serve, or a free/realloc of a pointer that
 * lies in the arena but is not a live block, ends the session. The allocator long-jumps to the innermost entry wrapper
 * (each takes a setjmp right before it calls the core); that entry and every later one return their failure value without
 * running the core, the runner ends the session with the memory message, and the host drops the whole arena in one step
 * after closing what the core left open. Nothing the core owns lives outside the arena and those tracked handles. */
#ifndef BB_GB_MEM_H
#define BB_GB_MEM_H
#include <dirent.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One entry into the core (a generated wrapper's local). */
typedef struct bb_gb_mem_frame {
 jmp_buf jump;
 struct bb_gb_mem_frame *outer;
 unsigned depth;   /* the depth before this entry */
 bool soft;        /* a cheat being switched on: running out refuses it instead of ending the session */
 bool refused;     /* set before the unwind of a soft entry that ran out */
} bb_gb_mem_frame;

/* A cheat is applied only if the arena keeps this much free afterwards (play, reset and option changes make no request;
 * a state load makes one of 8 bytes: docs/dev/gb-memory.md). */
enum { BB_GB_MEM_CHEAT_HEADROOM = 32 * 1024 };

/* What a session did (bb_gb_mem_close). */
typedef struct {
 size_t arena, peak, used, largest, requests, blocks_left;
 size_t failed_request, failed_used;   /* the request that ended the session (0: none) and the arena's use then */
 unsigned handles_closed;   /* files, folders and linear blocks the core left open, closed by the host */
 bool failed;
 const char *reason;        /* static text: "arena full", "bad free", ... */
} bb_gb_mem_stats;

/* The host's side. open: the block the session's core allocates from (NULL: no arena, the system heap; host tests). */
void bb_gb_mem_open(void *base, size_t bytes);
/* After the runner has closed the core: closes what the core left open, reports, forgets the arena (the caller frees
 * the block). Must be called at depth 0. */
void bb_gb_mem_close(bb_gb_mem_stats *out);
bool bb_gb_mem_failed(void);
/* Ends the session at the next opportunity (also used by the host's own checks). */
void bb_gb_mem_fail(const char *reason, size_t request);

/* The generated wrappers. enter: false = do not call the core (the session has failed, unless accessor; or another
 * thread is inside it). After a setjmp that returned nonzero, and after the call, leave. */
bool bb_gb_mem_enter(bb_gb_mem_frame *, bool accessor);
/* The cheat entry: an arena too full for it unwinds here with frame->refused set and the session going on; any other
 * failure (a damaged header, a bad free) still ends the session. */
bool bb_gb_mem_enter_soft(bb_gb_mem_frame *);
/* Cheats refused since the last call (bit n = the n-th cheat the runner set), recorded by the cheat entry. */
void bb_gb_mem_refuse_cheat(unsigned index);
uint32_t bb_gb_mem_take_refused_cheats(void);
void bb_gb_mem_leave(bb_gb_mem_frame *);
/* Around a call from the core into the frontend (callbacks, the cartridge hooks): returns the depth to restore. */
unsigned bb_gb_mem_callback_begin(void);
void bb_gb_mem_callback_end(unsigned depth);

/* Test builds: every block given and taken back (event 1 = allocation, 0 = free), with the core's call site. */
void bb_gb_mem_trace(void *p, size_t bytes, int event, void *caller) __attribute__((weak));
/* The arena's block list is consistent (every header, every link, the use count). */
bool bb_gb_mem_check(void);
#ifdef BB_GB_MEM_TEST
/* Host tests only: the request with this number (counted from bb_gb_mem_open, 1 = the first) is refused as a full
 * arena would refuse it. */
extern size_t bb_gb_mem_test_fail_at;
#endif
bool bb_gb_mem_in_arena(const void *p);

/* The renamed calls (the core's objects only). */
void *bb_gb_mem_malloc(size_t);
void *bb_gb_mem_calloc(size_t, size_t);
void *bb_gb_mem_realloc(void *, size_t);
void bb_gb_mem_free(void *);
char *bb_gb_mem_strdup(const char *);
void *bb_gb_mem_new(size_t);
void *bb_gb_mem_new_array(size_t);
void *bb_gb_mem_new_nothrow(size_t, const void *);
void *bb_gb_mem_new_array_nothrow(size_t, const void *);
void bb_gb_mem_delete(void *);
void bb_gb_mem_delete_array(void *);
void bb_gb_mem_delete_sized(void *, size_t);
void bb_gb_mem_delete_array_sized(void *, size_t);
void bb_gb_mem_delete_nothrow(void *, const void *);
void bb_gb_mem_delete_array_nothrow(void *, const void *);
FILE *bb_gb_mem_fopen(const char *, const char *);
int bb_gb_mem_fclose(FILE *);
int bb_gb_mem_open_fd(const char *, int, ...);
int bb_gb_mem_close_fd(int);
DIR *bb_gb_mem_opendir(const char *);
int bb_gb_mem_closedir(DIR *);
void *bb_gb_mem_linear_align(size_t, size_t);   /* 3DS builds */
void bb_gb_mem_linear_free(void *);
/* The C++ library's error helpers, renamed: they end the session (never return). */
__attribute__((noreturn)) void bb_gb_mem_throw_bad_alloc(void);
__attribute__((noreturn)) void bb_gb_mem_throw_bad_array_new_length(void);
__attribute__((noreturn)) void bb_gb_mem_throw_length_error(const char *);
__attribute__((noreturn)) void bb_gb_mem_throw_out_of_range_fmt(const char *, ...);
__attribute__((noreturn)) void bb_gb_mem_throw_out_of_range(const char *);
__attribute__((noreturn)) void bb_gb_mem_throw_logic_error(const char *);
__attribute__((noreturn)) void bb_gb_mem_throw_invalid_argument(const char *);
__attribute__((noreturn)) void bb_gb_mem_pure_virtual(void);
#endif
