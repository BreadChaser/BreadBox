/* The three PlayStation folder formatters that pinned code calls with snprintf's own arguments (make_path in emu.c,
 * gamecfg.c's settings name, the Continue writer's backup group). They stay in the app because a trampoline into the
 * resident module cannot pass on "..."; each takes its fixed arguments and calls the module's body. */
#include "ps1_progress_paths.h"
#if BB_PS1_FOLDERS
#include "cold_code.h"
#include <stdarg.h>

#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

/* fmt is "%s/%s%s" (dir, key, ext): make_path's only shape */
int ps1_format_progress(char *out, size_t cap, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	const char *dir = va_arg(ap, const char *), *key = va_arg(ap, const char *), *ext = va_arg(ap, const char *);
	va_end(ap);
	return ps1_route_progress(out, cap, dir, key, ext);
}

/* fmt is BBP_LOOSE_SETTINGS_FMT (key) */
int ps1_format_settings(char *out, size_t cap, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	const char *key = va_arg(ap, const char *);
	va_end(ap);
	return ps1_route_settings(out, cap, key);
}

/* fmt is "%s" (key) */
int ps1_format_backup_group(char *out, size_t cap, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	const char *key = va_arg(ap, const char *);
	va_end(ap);
	return ps1_route_backup_group(out, cap, key);
}
#endif
