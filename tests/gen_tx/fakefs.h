/* The fake card of tests/gen_tx: implements bbfs.h to the fault model M1 + M2 (fakefs.c). */
#pragma once
#include "bbfs.h"
#include <setjmp.h>

enum { FK_PATH = 384, FK_TRACE = 16384 };
enum { FK_STAT, FK_MKDIR, FK_CREATE, FK_OPEN, FK_WRITE, FK_READ, FK_SYNC, FK_CLOSE, FK_RENAME, FK_UNLINK, FK_RMDIR,
	FK_LIST, FK_KINDS };
enum { FK_TEAR_ASIS, FK_TEAR_ZERO, FK_TEAR_SHORT, FK_TEAR_STALE, FK_TEARS };
typedef struct { int kind; char a[200], b[200]; } fk_call;

void fk_reset(void);
void fk_arm(unsigned long cut_at, jmp_buf *jb);   /* the cut happens before call number cut_at */
void fk_disarm(void);                              /* stop cutting; the call count goes on */
void fk_fail(unsigned long at, bbfs_rc rc);        /* call number `at` returns rc without effect (0: off) */
unsigned long fk_calls(void);
const fk_call *fk_trace(unsigned long k);
unsigned fk_window(void);
uint64_t fk_window_sig(void);              /* the droppable operations, for de-duplicating images */
unsigned fk_open_writers(void);
void fk_crash(unsigned drop_mask, int tear);       /* bit i drops window op i (0 = older) */
void fk_settle(void);
void fk_mkdir_p(const char *path);
void fk_put(const char *path, const void *data, size_t len);
void fk_remove(const char *path);
void fk_remove_tree(const char *path);
extern unsigned fk_stall_ms;
bool fk_get(const char *path, const unsigned char **data, size_t *len);
bool fk_exists(const char *path);
typedef void (*fk_each)(const char *path, bool dir, const unsigned char *data, size_t len, void *context);
void fk_walk(fk_each each, void *context);
extern unsigned long fk_kind_count[FK_KINDS];
extern void (*fk_before)(int kind, const char *a, const char *b);   /* sees each call before it runs (NULL: none) */
extern uint64_t fk_free;

extern bool fk_guard_list_mutations;
