/* Weak fakes for the app around the GBA folder code, for host suites built in the folder layout's profile
 * (tests/common/folder_profile.sh): no system table, no Setup card, no postcard Toss, no log. A suite that defines any
 * of these itself keeps its own (a weak definition never wins). */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_registry.h"
#include "bb_save.h"
#include "bb_system.h"
#include "config_scope.h"
#include "control_model.h"
#include "gba_saveid.h"
#include "history.h"
#include "postcard_files.h"
#define WEAK __attribute__((weak))

WEAK const bb_system_t *const bb_systems[] = {NULL};
WEAK const unsigned bb_system_count = 0;
WEAK const bb_system_t *bb_system_by_id(const char *id) { (void)id; return NULL; }
WEAK void log_printf(const char *fmt, ...) { (void)fmt; }

WEAK bool bb_save_settle_timeout(uint64_t timeout) { (void)timeout; return true; }
WEAK bb_scope_read bb_scope_load(const char *path, bool (*parse)(FILE *, void *), void *data)
{
	(void)path; (void)parse; (void)data;
	return BB_SCOPE_MISSING;
}
WEAK bool postcard_has_pending_toss(const char *game_folder) { (void)game_folder; return false; }
WEAK bool postcard_recover_toss_folder(const char *game_folder) { (void)game_folder; return true; }
WEAK void gba_launch_progress_asked(void) {}
WEAK bool gba_launch_step(unsigned at) { (void)at; return false; }
WEAK int gba_legacy_versions(time_t current, time_t older) { (void)current; (void)older; return 0; }
WEAK bool gba_legacy_play_without_battery(void) { return false; }
WEAK int gba_legacy_library(const char *path, unsigned row, gba_legacy_game *game) { (void)path; (void)row; (void)game; return 0; }
WEAK bool history_adopt(const char *group, hist_kind_t kind, const char *ext, const char *file, const char *thm, time_t when,
	hist_entry_t *out)
{
	(void)group; (void)kind; (void)ext; (void)file; (void)thm; (void)when; (void)out;
	return false;
}
#endif
