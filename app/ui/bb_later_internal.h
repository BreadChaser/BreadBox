#pragma once
#include "bb_save.h"
/* Reserve leaves the queue locked on success. Finish with exactly one submit. */
bool bb_later_reserve(void);
void bb_later_submit(bb_later_kind kind,bb_later_task *task);
bool bb_later_try_task(bb_later_kind kind,bb_later_task *task);
bool bb_later_retry(void (*run)(void *));
void bb_writer_log(const char *what);
