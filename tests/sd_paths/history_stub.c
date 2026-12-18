/* Host tests that link the route and the mover but never retire a moved file: the backup ring is not under test. */
#include "history.h"

bool history_adopt(const char *group, hist_kind_t kind, const char *ext, const char *file, const char *thm, time_t when,
	hist_entry_t *out)
{
	(void)group; (void)kind; (void)ext; (void)file; (void)thm; (void)when; (void)out;
	return false;
}

/* The mover and the route log (a refused or failed move); a suite that does not show the log links this. */
__attribute__((weak)) void log_printf(const char *fmt, ...) { (void)fmt; }
