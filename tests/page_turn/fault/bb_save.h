#pragma once
#include "stubs.h"
void bb_later_read(bb_later_file *r); int bb_later_state(bb_later_file *r); void bb_later_cancel(bb_later_file *r);
void bb_later(void (*fn)(void *), void *arg);
