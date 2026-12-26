#pragma once
#include <stdbool.h>
#include <stdio.h>

/* A menu or deferred writer can signal the existing Settings failure notice.
 * Standalone profile readers and tools do not link the frontend. */
extern void config_save_failed(void) __attribute__((weak));
static inline void bb_scope_report_failure(void)
{
 if(config_save_failed)config_save_failed();
}

typedef enum { BB_SCOPE_MISSING, BB_SCOPE_READ, BB_SCOPE_UNREADABLE, BB_SCOPE_PARTIAL } bb_scope_read;

static inline bool bb_scope_can_write(bb_scope_read result)
{ return result==BB_SCOPE_READ || result==BB_SCOPE_MISSING; }

bb_scope_read bb_scope_load(const char *path, bool (*parse)(FILE *,void *), void *data);
/* Read exactly one file without trying transaction recovery. */
bb_scope_read bb_scope_read_file(const char *path, bool (*parse)(FILE *,void *), void *data);
