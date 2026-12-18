#pragma once
#include <stdbool.h>
#include <stdio.h>

typedef enum { BB_SCOPE_MISSING, BB_SCOPE_READ, BB_SCOPE_UNREADABLE, BB_SCOPE_PARTIAL } bb_scope_read;

static inline bool bb_scope_can_write(bb_scope_read result)
{ return result==BB_SCOPE_READ || result==BB_SCOPE_MISSING; }

bb_scope_read bb_scope_load(const char *path, bool (*parse)(FILE *,void *), void *data);
/* Read exactly one file without trying transaction recovery. */
bb_scope_read bb_scope_read_file(const char *path, bool (*parse)(FILE *,void *), void *data);
