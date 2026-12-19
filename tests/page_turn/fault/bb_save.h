#pragma once
#include "stubs.h"
typedef enum { BB_JOB_PAGE_BACK } bb_later_kind;   /* the real one: include/breadbox/bb_save.h */
void bb_later_read(bb_later_kind kind, bb_later_file *r); int bb_later_state(bb_later_file *r); void bb_later_cancel(bb_later_file *r);
void bb_later(bb_later_kind kind, void (*fn)(void *), void *arg);
