/* The settings writer runs on the later thread, independently of Setup's index worker. */
#pragma once
#include "bb_paths.h"
#include "cold_code.h"
#include "safefile.h"

static BB_MENU_CODE bool config_write(const char *text, size_t length)
{
	bbp_settings_lock(true);
	const char *path = bbp_config_file();
	FILE *f = bbp_family_blocked(true) ? NULL : safe_begin(path);
	bool ok = f && safe_finish(f, path, fwrite(text, 1, length, f) == length);
	bbp_settings_lock(false);
	return ok;
}
