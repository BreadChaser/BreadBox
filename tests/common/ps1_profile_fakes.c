/* A weak fake for host suites built in the folder layout's profile that include the PlayStation settings page
 * (systems/ps1/ps1_settings_ui.c: settings-b, look-equivalence) but not the mover: every game reads as never moved (its
 * 0.9.5 files), which is what those suites' fixtures are. Linked by tools/build/host-profile-cc.sh; a suite that links
 * the mover keeps the real one (a weak definition never wins). */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include <stddef.h>

__attribute__((weak)) int ps1_route_for_save(const char *path, const char *save_name, char *folder, size_t cap)
{
	(void)path;
	(void)save_name;
	if (cap) folder[0] = 0;
	return 1;   /* BBP_ROUTE_LEGACY */
}
#endif
