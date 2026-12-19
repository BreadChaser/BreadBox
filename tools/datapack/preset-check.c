/* Bridge the producer checker to the same preset parser used on the 3DS. */
#include "app_config.h"
#include "presets.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

bool g_new3ds;
psx3d_config g_cfg;
char sw_opt[8][48];
bool config_in_game(void) { return false; }
void cheats_disc_changed(void) {}
void options_mark_updated(void) {}
bool config_rewind_on(void) { return false; }

void log_printf(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	vfprintf(stderr, fmt, args);
	va_end(args);
}

int main(int argc, char **argv)
{
	if (argc != 7) return 2;
	int version = atoi(argv[3]), defaults = atoi(argv[5]);
	unsigned count = strtoul(argv[4], NULL, 10);
	if (atoi(argv[6]) != PRESET_SCHEMA_VERSION) return 1;
	return !(game_presets_validate(argv[1], argv[2], version, count) && defaults_version() == defaults);
}
