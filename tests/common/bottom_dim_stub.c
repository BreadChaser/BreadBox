/* The idle dim of the bottom screen (bottom_dim.h) is tested on its own (tests/bottom_dim); suites that link a file which
 * restarts it get this stand-in. */
#include "bottom_dim.h"
bool bottom_dim_activity(void) { return false; }
void bottom_dim_resume(void) {}
