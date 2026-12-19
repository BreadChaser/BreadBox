/* Release-build no-op stubs for the developer remote (BB_DEV_REMOTE=0).
 * Keeps pinned emulation frame functions byte-identical to dev builds while
 * compiling out devnet (TCP server), devcontrol (command parser), and
 * devupdate (LAN CIA installer). */
#include "cold_code.h"
#include "devtools.h"
BB_MENU_OBJECT_TEXT_CONST;

void dev_authorize(void) {}
bool dev_enabled(void) { return false; }
bool dev_batch_active(void) { return false; }
void dev_interrupt(void) {}
#ifdef BB_UI_FIXTURES
bool dev_tick_home(bool wall_camera_ready) { (void)wall_camera_ready; return false; }
#endif
int dev_ui_pending(void) { return 0; }
int dev_ui_take(void) { return 0; }
bool dev_covers_blocked(void) { return false; }
void dev_init(void) {}
void dev_shutdown(void) {}
bool dev_shutdown_timeout(uint64_t timeout) { (void)timeout; return true; }
bool dev_tick(bool playing) { (void)playing; return false; }
void dev_tick_keys(void) {}
bool dev_transition(void) { return false; }
bool dev_exiting(void) { return false; }
bool dev_next_game(char *path, char *save, char *title)
{
	(void)path; (void)save; (void)title;
	return false;
}
bool dev_remote_game(void) { return false; }
void dev_local_game(void) {}
void dev_game_started(const char *title, bool state_ok) { (void)title; (void)state_ok; }
void dev_game_refused(const char *why) { (void)why; }
void dev_game_ended(bool ok) { (void)ok; }
#ifdef BB_REMOTE_RUN_FAILED_REPLY
char *dev_load_failed_reply(size_t *cap) { (void)cap; return NULL; }
#endif
void dev_system_sample(const char *system, double elapsed, unsigned emulated, unsigned drawn, unsigned shown,
                       double frame_ms, double present_ms, const char *audio, double guest_fps, const char *fields)
{
	(void)system; (void)elapsed; (void)emulated; (void)drawn; (void)shown;
	(void)frame_ms; (void)present_ms; (void)audio; (void)guest_fps; (void)fields;
}
void dev_sample(const statsview_sample *s, const char *probe, int top_lum, double cycles, double ev0, double ev1)
{
	(void)s; (void)probe; (void)top_lum; (void)cycles; (void)ev0; (void)ev1;
}
void dev_reply(const char *json) { (void)json; }
bool dev_update(const char *args, char *result, size_t capacity)
{
	(void)args; (void)result; (void)capacity;
	return false;
}
