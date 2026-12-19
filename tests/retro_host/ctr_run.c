/* The shared 3DS runner (systems/common/retro_ctr.c, compiled unchanged) with a fake core and fake device services:
 * a game whose picture texture cannot be allocated, or whose core runs out of memory in play, ends with the memory
 * message, and everything the launch took (linear blocks, the core session, the save session, the APT hook, the sound
 * and play-log sessions, cheats, the texture) has been given back. A normal session is the control. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../systems/common/retro_ctr.c"
#include "bb_profile.h"
#include <sys/stat.h>

static unsigned milestone;
void bb_loading_tick(bool cancel) { assert(!cancel); }
void bb_loading_report(unsigned at, unsigned ceiling, unsigned ms, bool cancel)
{
 assert(!cancel && ms && at < ceiling);
 assert(at == 340 || at == milestone);
 milestone = ceiling;
}

/* ---- counters: every take has its give ---- */
static struct { int linear, save, apt, playlog, cheats, dev_game, textures, core_loaded; } open_now;
static bool texture_ok = true, rights = true, core_fails_in_play, core_fails_after_loop, made_continue;
static unsigned loop_frames, loop_limit, frames_run, texture_inits, texture_deletes;
static unsigned battery_notices, timing_samples, card_notices;
static bool card_notice_in_play;
static bool simulate_battery_failure, abort_rewind, poisoned, check_timing;
static bool continue_bad, continue_stopped;


void *linearAlloc(size_t n) { open_now.linear++; return calloc(1, n); }
void linearFree(void *p) { if(p) { open_now.linear--; free(p); } }
u64 svcGetSystemTick(void) { static u64 t; return t += SYSCLOCK_ARM11 / 240; }
void svcSleepThread(s64 n) { (void)n; }
/* HOME -> Close at the loop's end: aptShouldClose turns true (and with rights_go, GSP is given up) as aptMainLoop
 * ends the game; from then on no GPU call may come (counted in gpu_after_close). */
static bool closing, close_at_end, rights_go, abandoned, pending_reader, reader_blocked;
enum { CLOSE_NONE, CLOSE_LEFT_FLUSH, CLOSE_RIGHT_UPLOAD };
static int close_point;
static C3D_Tex *reader_texture;
static unsigned present_calls, stereo_draws;
static unsigned gpu_after_close;
bool aptShouldClose(void) { return closing; }
bool aptMainLoop(void)
{
 if(!closing && loop_frames++ < loop_limit)
  return true;
 if(close_at_end)
  closing = true, rights = rights && !rights_go;
 return false;
}
static void (*apt_event)(APT_HookType, void *);
void aptHook(aptHookCookie *c, void (*f)(APT_HookType, void *), void *u) { (void)c; (void)u; apt_event = f; open_now.apt++; }
void aptUnhook(aptHookCookie *c) { (void)c; open_now.apt--; }
bool gspHasGpuRight(void) { return rights; }
int GSPGPU_FlushDataCache(const void *p, u32 n)
{
 (void)p; (void)n;
 gpu_after_close += closing;
 if(close_point == CLOSE_LEFT_FLUSH && frames_run == 1)closing = true;
 return 0;
}
void bb_exit_abandon(void) { abandoned = true; }
bool bb_exit_abandoned(void) { return abandoned; }
bool C3D_TexInit(C3D_Tex *t, u16 w, u16 h, int f)
{
 (void)f;
 texture_inits++;
 if(!texture_ok)
  return false;
 t->width = w, t->height = h, t->size = (u32)w * h * 2, t->data = calloc(1, t->size);
 open_now.textures++;
 return true;
}
void C3D_TexDelete(C3D_Tex *t)
{
 assert(!pending_reader || reader_texture != t);
 free(t->data); t->data = NULL; open_now.textures--; texture_deletes++;
}
void C3D_TexSetFilter(C3D_Tex *t, int a, int b) { (void)t; (void)a; (void)b; }
void C3D_TexSetWrap(C3D_Tex *t, int a, int b) { (void)t; (void)a; (void)b; }
void C2D_Prepare(void) {}
#ifdef BB_RETRO_LAYERED_PICTURE
extern int ui_eye;
static C3D_Tex *drawn[3];   /* the texture the last draw used for the left eye (0), the flat view (1), the right eye (2) */
#endif
void C2D_DrawImageAt(C2D_Image i, float x, float y, float z, const C2D_ImageTint *t, float sx, float sy)
{
 if(i.tex != &texture)stereo_draws++;
#ifdef BB_RETRO_LAYERED_PICTURE
 drawn[ui_eye + 1] = i.tex;
#endif
 (void)x; (void)y; (void)z; (void)t; (void)sx; (void)sy;
}
/* The GPU frame: upload_now opens it, a present or video_hold (the frame boundary) closes it. */
static bool in_frame;
static unsigned frame_begins;
void video_gpu_idle(void) { gpu_after_close += closing; }
void video_gpu_frame_begin(void) { gpu_after_close += closing; in_frame = true; frame_begins++; }
void video_hold(void) { gpu_after_close += closing; in_frame = false; }
void video_gpu_wait_previous(void) {}
void video_gpu_discard_frame(void) { in_frame = false; }
bool video_gpu_wait_readers(void)
{
 if(reader_blocked && closing)return false;
 pending_reader = false;
 return true;
}
bool video_gpu_retire(void) { return !in_frame && video_gpu_wait_readers(); }
void video_texture_unbind(void) { assert(!closing && !pending_reader); }
void video_present(bool a, void (*draw)(void *), void (*b)(void *), void *c)
{
 gpu_after_close += closing; (void)a; (void)b; (void)c;
 ++present_calls;
 draw(NULL);
#ifdef BB_RETRO_LAYERED_PICTURE
 if(ui_wants_3d){
  ui_eye = -1;   /* each eye draws its own texture, never the flat picture */
  draw(NULL);
  ui_eye = 1;
  draw(NULL);
  ui_eye = 0;
 }
#endif
 if(!closing){
  pending_reader = true;
  reader_texture = &texture;
 }
 in_frame = false;
}
void ui_begin(void) {}
void ui_game_blank(void *p) { (void)p; }
void ui_speed_badge(int dir) { (void)dir; }
void ui_game_notice(const char *text, bool alert)
{
 (void)alert;
 if(!strcmp(text, "Not saved. Check the SD card."))
  card_notices++;
 if(!strcmp(text, "Could not save. Check the SD card before quitting."))
  battery_notices++;
}
void theme_game_begin(void) {}
size_t bb_mem_heap_largest(void) { return 0; }
u32 input_hotkey_mask(int i) { (void)i; return 0; }
void bb_speed_begin(uint32_t held, bool slow) { (void)held; (void)slow; }
static unsigned speed_pauses, quick_loads;
static bool quick_load_once;   /* the Quick load hotkey on the third frame */
void bb_speed_pause(uint32_t held) { (void)held; speed_pauses++; }
uint32_t bb_speed_input(uint32_t held, uint32_t ff, uint32_t rw) { (void)ff; (void)rw; return held; }
static bool ff_on;   /* fast forward held for the whole session */
bool bb_speed_ff(void) { return ff_on; }
bool bb_speed_rewinding(void) { return abort_rewind; }
int bb_speed_rewind_frame(bool *restart) { host.invalid = *restart = true; return BB_SPEED_REWIND_FAILED; }
void bb_speed_capture(void) {}
void bb_speed_reset(void) {}
unsigned bb_speed_history_kib(void) { return 0; }
int bb_retro_rewind_open(bb_retro_host *h, size_t n, int core) { (void)h; (void)n; (void)core; return BB_RETRO_REWIND_OFF; }
void bb_retro_rewind_close(void) {}
#ifndef BB_RETRO_LAYERED_PICTURE
bool ui_wants_3d;
#endif
bool g_new3ds = true;
bool sw_nosound = true;
static bool device_open, device_paused;
static unsigned audible;
static bb_profile cart;
bool audio_init(double rate) { assert(!device_open && rate == 32768); device_open = true; device_paused = false; return true; }
void audio_exit(void) { assert(device_open); device_open = false; }
void audio_pause(bool p) { assert(device_open); device_paused = p; }
size_t audio_write(const int16_t *p, size_t n)
{
 assert(device_open && !device_paused && n == 1 && p[0] && p[1]);
 audible++;
 return n;
}
void audio_stats(char *s, size_t n) { snprintf(s, n, "audio"); }
void input_poll(void) {}
u32 input_keys_held(void) { return 0; }
u32 input_keys_down(void) { return 0; }
bb_controls bb_active_controls;
void bb_controls_device_open(bb_controls *c, const char *s, const char *k, bool b) { (void)c; (void)s; (void)k; (void)b; }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
void bb_controls_device_open_game(bb_controls *c, const bbp_game *g, bool b) { bb_controls_device_open(c, g->system, g->key, b); }
#endif
void bb_controls_map(const bb_controls *c, uint32_t out[16], uint32_t *a, uint32_t *b) { (void)c; (void)out; *a = *b = 0; }
unsigned bb_controls_actions(const bb_controls *c, uint32_t h, uint32_t d, uint32_t *out) { (void)c; (void)h; (void)d; (void)out; if(quick_load_once && frames_run == 3) { quick_load_once = false; return 4; } return 0; }
int bb_setting(const bb_system_t *s, unsigned i) { (void)s; return i < cart.count ? cart.value[i] : 1; }
/* Cheats: three saved as on when fake_cheats is set; the core refuses the ones refused_script names, call by call. */
static bool fake_cheats;
static uint32_t refused_script[4];
static unsigned refused_calls, cheat_applies;
static char last_notice[160];
static unsigned fake_count;static bool fake_on[3];
void bb_cheats_open_with(bb_cheats *c, const char *s, const char *k, void (*r)(void), void (*set)(unsigned, bool, const char *),
                         const char *db_path, const uint8_t *db_key, unsigned max_active, bool (*valid)(const char *))
{
 (void)s; (void)k; (void)r; (void)set; (void)db_path; (void)db_key; (void)max_active;
 assert(!valid);  /* The fake core does not provide a validator. */
 open_now.cheats++;
 if(fake_cheats) {
  (void)c;
  fake_count = 3;
  for(unsigned i = 0; i < 3; ++i)
   fake_on[i] = true;
 }
}
void bb_cheats_open(bb_cheats *c, const char *s, const char *k, void (*r)(void), void (*set)(unsigned, bool, const char *),
                    const char *db_path, const uint8_t *db_key, unsigned max_active)
{
 bb_cheats_open_with(c, s, k, r, set, db_path, db_key, max_active, NULL);
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* The folder build opens cheats by the game (its folder): the same fake, keyed as before. */
void bb_cheats_open_game(bb_cheats *c, const struct bbp_game *g, void (*r)(void), void (*set)(unsigned, bool, const char *),
                         const char *db_path, const uint8_t *db_key, unsigned max_active, bool (*valid)(const char *))
{
 bb_cheats_open_with(c, g->system, g->key, r, set, db_path, db_key, max_active, valid);
}
#endif
unsigned bb_cheats_count(const bb_cheats *c) { (void)c; return fake_count; }
const char *bb_cheats_label(bb_cheats *c, unsigned i) { static const char *const names[3] = {"One", "Two", "Three"}; (void)c; return names[i]; }
bool bb_cheats_enabled(const bb_cheats *c, unsigned i) { (void)c; return fake_on[i]; }
const char *bb_cheats_note(bb_cheats *c, unsigned i) { (void)c; (void)i; return NULL; }
void bb_cheats_enter(bb_cheats *c) { (void)c; }
static unsigned cheat_leaves;
void bb_cheats_leave(bb_cheats *c) { (void)c; cheat_leaves++; }
const char *bb_cheats_refusal(const bb_cheats *c) { (void)c; return "Could not save cheats"; }
int bb_cheats_nth_on(const bb_cheats *c, unsigned n)
{
 (void)c;
 for(unsigned i = 0, k = 0; i < fake_count; ++i)
  if(fake_on[i] && k++ == n) return (int)i;
 return -1;
}
void bb_cheats_force_off(bb_cheats *c, unsigned i) { (void)c; (void)i; cheat_applies++; }
void bb_cheats_close(bb_cheats *c) { (void)c; open_now.cheats--; }
bool bb_cheats_toggle(bb_cheats *c, unsigned i) { (void)c; fake_on[i] = !fake_on[i]; cheat_applies++; return true; }
void bb_cheats_apply(bb_cheats *c) { (void)c; cheat_applies++; }
uint32_t bb_core_cheats_refused(void) { return refused_calls < 4 && refused_script[refused_calls] ? refused_script[refused_calls++] : 0; }
const char *bb_cheats_keyboard(bb_cheats *c) { (void)c; return NULL; }
void playlog_begin(const char *m) { (void)m; open_now.playlog++; }
void playlog_end(void) { if (open_now.playlog) open_now.playlog--; }
void playlog_pause(bool p) { (void)p; }
u32 playlog_played(void) { return 0; }
void home_note_game(const char *a, const char *b, const char *c, const char *d) { (void)a; (void)b; (void)c; (void)d; }
void dev_game_started(const char *p, bool s) { (void)p; (void)s; assert(milestone == 960); open_now.dev_game++; }
void dev_game_ended(bool s) { (void)s; open_now.dev_game--; }
void dev_system_sample(const char *a, double b, unsigned c, unsigned d, unsigned e, double f, double g, const char *h, double i, const char *j)
{
 (void)a; (void)b; (void)d; (void)h; (void)i; (void)j;
 if(check_timing && c >= 16 && e >= 16) {
  if(f <= 16 || f >= 17 || g <= 4 || g >= 5)
   fprintf(stderr, "timing sample: %u frames %.6f ms, %u pictures %.6f ms\n", c, f, e, g);
  assert(f > 16 && f < 17 && g > 4 && g < 5);
  timing_samples++;
 }
}
bool dev_tick(bool b) { (void)b; return false; }
static const bb_save_config *save_config;
static void take_picture(void)
{
 static uint16_t px[BB_THUMB_MAX_W * BB_THUMB_MAX_H];
 unsigned w, h;
 if(save_config && save_config->picture)
  (void)save_config->picture(px, &w, &h);
}
int dev_ui_pending(void) { return DEV_UI_NONE; }
int dev_ui_take(void) { return 0; }
/* A damaged battery (1) or clock (2) file: the save service asks the runner's question (bb_save_on_damage), which must
 * be set while it begins and cleared after; the player's answer comes from damage_answer. Back = no start, no error. */
static int (*damage_ask_now)(const bb_save_damage *);
static int damage_case, damage_answer, damage_questions;
static unsigned went_back;
void bb_continue_went_back(void) { went_back++; }   /* the shell then records nothing of the game (main.c start_game) */
void bb_save_on_damage(int (*ask)(const bb_save_damage *)) { damage_ask_now = ask; }
bool dev_remote_game(void) { return false; }
int ui_confirm_pick_n(const char *t, const char *m, const char *const *a, int n, int lit) { (void)t; (void)m; (void)a; (void)n; (void)lit; damage_questions++; return -1; }
static bool through_destructive;   /* every question about a damaged save or clock loses something: it must use the destructive entry (its A waits) */
bool ui_confirm_choice(const char *t, const char *m, const char *a, const char *b, bool g);
bool ui_confirm_destructive(const char *t, const char *m, const char *a, const char *b, bool g) { through_destructive = true; return ui_confirm_choice(t, m, a, b, g); }
bool ui_confirm_choice(const char *t, const char *m, const char *a, const char *b, bool g)
{
 (void)t; (void)b; (void)g;
 assert(through_destructive);through_destructive = false;
 damage_questions++;
 assert(strstr(m, damage_case == 2 ? "clock" : "save") && strstr(m, ".bad") && (a[0] == 'A'));
 return damage_answer == BB_DAMAGE_EMPTY;
}
bool bb_save_begin(const bb_save_config *c, char *e, size_t n)
{
 save_config = c;
 assert(damage_ask_now);   /* the runner's question is in place while the save files are read */
 if(damage_case) {
  bb_save_damage d = {.clock = damage_case == 2};
  if(damage_ask_now(&d) == BB_DAMAGE_BACK) {
   if(n) e[0] = 0;
   return false;
  }
 }
 open_now.save++; poisoned = continue_stopped = false; return true;
}
/* Like the real one: the Continue point takes the newest picture (bb_save_state_end -> state_take -> picture). */
bool bb_save_end(bool make_continue) { if(make_continue) take_picture(); made_continue = make_continue; open_now.save--; return !poisoned; }
const char bb_save_continue_failed[] = "Could not load Continue. Your Continue point and saves are kept.";
bool bb_save_stopped(void) { return continue_stopped; }
bool bb_save_take_stopped(void) { bool was = continue_stopped; continue_stopped = false; return was; }
bool bb_save_runnable(void) { return !poisoned && !continue_stopped; }
void bb_save_invalidate(void) { poisoned = true; }
bool bb_save_failed(void) { return simulate_battery_failure && frames_run >= 2; }
bool bb_save_continue_present(unsigned slot) { (void)slot; return false; }
bool bb_save_state(unsigned slot, bool save)
{
 if(continue_bad && slot == BB_SLOT_CONTINUE && !save)continue_stopped = true;
 return !continue_stopped;
}
bool bb_save_queue(void) { return true; }
/* Entry points that take the newest picture between frames: a postcard (picture), a quick save or the pause card
 * (flush_picture), HOME/sleep (the APT hook's checkpoint takes the picture). */
enum { ENTRY_NONE, ENTRY_POSTCARD, ENTRY_QUICK, ENTRY_SUSPEND };
static int entry_point;
static unsigned entry_uploads;   /* entries that really uploaded a deferred picture (opened a frame) */
void bb_session_tick(void)
{
 /* A frame skipped when frames_run was odd has run (frames_run is even now) and left its picture deferred. */
 if((frames_run & 1) || entry_point == ENTRY_NONE)
  return;
 assert(deferred.valid);
 unsigned begins = frame_begins;
 if(entry_point == ENTRY_POSTCARD) take_picture();
 if(entry_point == ENTRY_QUICK) flush_picture();
 if(entry_point == ENTRY_SUSPEND && apt_event) { apt_event(APTHOOK_ONSUSPEND, NULL); apt_event(APTHOOK_ONRESTORE, NULL); }
 entry_uploads += frame_begins > begins;
 assert(!in_frame);
}
static bb_pause_config pause_config;
void bb_pause_begin(const bb_pause_config *c) { pause_config = *c; }
void bb_pause_notice(const char *s) { snprintf(last_notice, sizeof(last_notice), "%s", s); }
int bb_pause_prompt(void) { return BB_CONTINUE_ASK; }
bool bb_pause_run(void) { return false; }
bool bb_pause_active(void) { return false; }
bool bb_pause_quick(bool s) { if(!s) quick_loads++; return true; }
bool bb_pause_suspend(bool m) { (void)m; pause_config.pause(true); take_picture(); return true; }
void bb_pause_restore(void) { pause_config.pause(false); }
void log_printf(const char *fmt, ...) { (void)fmt; }
bool bb_core_memory_failed(void) { return (core_fails_in_play && frames_run >= 3) || (core_fails_after_loop && loop_frames > loop_limit); }

/* ---- the fake core: a 160x144 picture a frame ---- */
static retro_environment_t env;
static retro_video_refresh_t video;
static bool activate(void) { return true; }
static void deactivate(void) {}
static void set_env(retro_environment_t cb) { env = cb; }
static void set_video(retro_video_refresh_t cb) { video = cb; }
static void set_sample(retro_audio_sample_t cb) { (void)cb; }
static retro_audio_sample_batch_t samples;
static void set_batch(retro_audio_sample_batch_t cb) { samples = cb; }
static void set_poll(retro_input_poll_t cb) { (void)cb; }
static void set_input(retro_input_state_t cb) { (void)cb; }
static void nothing(void) {}
static void info(struct retro_system_info *i) { memset(i, 0, sizeof(*i)); i->need_fullpath = true; }
static void av(struct retro_system_av_info *a) { *a = (struct retro_system_av_info){.geometry = {160, 144, 160, 144, 160.f / 144}, .timing = {60, 32768}}; }
static bool load(const struct retro_game_info *g) { (void)g; open_now.core_loaded++; return true; }
static void unload(void) { open_now.core_loaded--; }
static void run_frame(void)
{
 static uint16_t picture[160 * 144];
 video(picture, 160, 144, 320);
 assert(samples((int16_t[]){17, -17}, 1) == 1);
 frames_run++;
 if(card_notice_in_play && frames_run == 3)save_config->notice("Not saved. Check the SD card.");   /* the save service says so (a rewind from the Pause card, an autosave) */
}
static void *memory(unsigned id) { (void)id; return NULL; }
static size_t memory_size(unsigned id) { (void)id; return 0; }
static size_t core_state_size(void) { return 0; }
static bool serialize(void *p, size_t n) { (void)p; (void)n; return false; }
static bool unserialize(const void *p, size_t n) { (void)p; (void)n; return false; }
static const bb_retro_core core = {.activate = activate, .deactivate = deactivate, .set_environment = set_env, .set_video_refresh = set_video,
 .set_audio_sample = set_sample, .set_audio_sample_batch = set_batch, .set_input_poll = set_poll, .set_input_state = set_input,
 .init = nothing, .deinit = nothing, .run = run_frame, .reset = nothing, .unload_game = unload, .load_game = load,
 .get_system_info = info, .get_system_av_info = av, .get_memory_data = memory, .get_memory_size = memory_size,
 .serialize_size = core_state_size, .serialize = serialize, .unserialize = unserialize};
static bool skip_alternate;
static void always_show(bool *skip) { *skip = skip_alternate && (frames_run & 1); }
static const bb_retro_ext extension = {.before_frame = always_show};
#ifdef BB_RETRO_LAYERED_PICTURE
/* 3D: prepare and release make and delete render targets (gb_stereo_ctr.c), so no frame may be open when they run. */
bool ui_wants_3d;
int ui_eye;
void bb_session_set_stereo(bool on) { (void)on; }
static unsigned prepares, releases, normal_prepares, pair_uploads, pause_calls, resume_calls;
static bool pair_available;
static C3D_Tex left_eye, right_eye;
static bool eyes_missing;   /* the adapter has no eye texture to give */
static void s_disarm(void) {}
static void s_prepare(bool normal, bool screen) { (void)screen; assert(!in_frame); prepares++; normal_prepares += normal; }
static bool s_upload(unsigned w, unsigned h, unsigned tw, unsigned th, bool f)
{
 (void)w; (void)h; (void)tw; (void)th; (void)f;
 assert(in_frame && !closing);
 ++pair_uploads;
 if(close_point == CLOSE_RIGHT_UPLOAD && frames_run == 1)closing = true;
 return pair_available;
}
static void *s_texture(bool right) { return eyes_missing ? NULL : right ? (void *)&right_eye : (void *)&left_eye; }
static void s_measure(uint64_t c, uint64_t unshown, bool shown, bool layered)
{ assert(unshown <= c); (void)shown; (void)layered; }
static void s_pause(bool paused) { if(paused)++pause_calls; else ++resume_calls; }
static void s_report(void) {}
static void s_release(void) { assert(!in_frame); releases++; }
static const bb_retro_stereo_ops fake_stereo = {.disarm = s_disarm, .prepare = s_prepare, .upload = s_upload, .texture = s_texture,
 .measure = s_measure, .pause = s_pause, .report = s_report, .release = s_release};
#endif
static bb_system_t fake_system = {.id = "fake"};

static bb_run_result session(char *error, size_t cap, unsigned limit)
{
 bb_retro_desc desc = {.system = &fake_system, .core = &core, .ext = &extension, .defer_skipped = skip_alternate, .big_content_rules = true, .screen_size = 1, .common_settings = cart.count != 0, .max_width = 256, .max_height = 256};
 static bb_launch launch;
 static bb_entry entry;
 memset(&launch, 0, sizeof(launch)), memset(&entry, 0, sizeof(entry));
 launch.path = "fake.gb", launch.slot = -1, launch.entry = &entry, launch.resume = continue_bad;
 snprintf(launch.id.key, sizeof(launch.id.key), "GB3-TEST");
 snprintf(entry.title, sizeof(entry.title), "Fake");
 loop_frames = 0, loop_limit = limit, frames_run = 0, texture_inits = texture_deletes = 0;
 bb_retro_ctr_speed(&(bb_retro_speed){.fast_forward = abort_rewind || ff_on});
 milestone = 0;
 return bb_retro_ctr_run(&launch, &desc, error, cap);
}

static void everything_given_back(const char *what)
{
 if(open_now.linear || open_now.save || open_now.apt || open_now.playlog || open_now.cheats || open_now.dev_game || open_now.textures || open_now.core_loaded) {
  fprintf(stderr, "%s: still held: linear %d save %d apt %d playlog %d cheats %d dev %d textures %d core %d\n", what, open_now.linear, open_now.save,
          open_now.apt, open_now.playlog, open_now.cheats, open_now.dev_game, open_now.textures, open_now.core_loaded);
  assert(0);
 }
}

/* A new session must not inherit a speed mute. The third row belongs to
 * the system and its zero value must not gate audio. */
static void sound_start(const char *id, bool game)
{
 static const bb_setting_desc schema[] = {
  {.key="screen_size", .kind=BB_SET_CHOICE, .nvalues=3, .def={1,1}},
  {.key="filter", .kind=BB_SET_TOGGLE},
  {.key="rewind", .kind=BB_SET_TOGGLE}
 };
 fake_system.id = id;
 bb_profile_open(&cart, id, "settings", "CART", schema, 3, BB_NEW);
 const char *path = game ? cart.game_path : cart.system_path;
 FILE *f = fopen(path, "w");
 assert(f && fputs("audio=0\nfilter=1\n", f) >= 0 && !fclose(f));
 bb_profile_open(&cart, id, "settings", "CART", schema, 3, BB_NEW);
 assert(cart.value[1] && !cart.value[2]);
 char error[160] = {0};
 sw_nosound = false;
 audible = 0;
 ff_on = true;
 assert(session(error, sizeof error, 3) == BB_RUN_QUIT && frames_run && !audible && !device_open);
 ff_on = false;
 assert(session(error, sizeof error, 1) == BB_RUN_QUIT && frames_run == 1);
 assert(audible == 1 && !device_open);
 f = fopen(path, "r");
 char saved[48] = {0};
 assert(f && fread(saved, 1, sizeof saved - 1, f) == strlen("audio=0\nfilter=1\n") && !fclose(f));
 assert(!strcmp(saved, "audio=0\nfilter=1\n") && !remove(path));
 sw_nosound = true;
 cart.count = 0;
 fake_system.id = "fake";
}

int main(void)
{
 char error[160];
 static const char message[] = "Could not start the game\nCould not fit the cartridge in memory.";

 continue_bad = true;error[0] = 0;
 bb_run_result refused = session(error, sizeof(error), 10);
 assert(!frames_run);
 assert(!made_continue);
 assert(refused == BB_RUN_FAILED);
 assert(!strcmp(error, bb_save_continue_failed));
 assert(!continue_stopped);
 everything_given_back("damaged Continue");
 continue_bad = false;

 /* control: a normal session of 60 frames ends as a quit, the texture was made once and given back */
 error[0] = 0;
 check_timing = true;
 assert(session(error, sizeof(error), 60) == BB_RUN_QUIT && !error[0]);
 assert(frames_run >= 60 && texture_inits == 1 && texture_deletes == 1 && made_continue);
 everything_given_back("control");
 assert(timing_samples > 0);
 check_timing = false;

 mkdir("sdmc:", 0700);
 mkdir("sdmc:/3ds", 0700);
 mkdir("sdmc:/3ds/BreadBox", 0700);
 for(unsigned scope = 0; scope < 2; scope++) {
  sound_start("nes", scope);
  sound_start("gb", scope);
 }

 simulate_battery_failure = true;
 battery_notices = 0;
 assert(session(error, sizeof(error), 300) == BB_RUN_QUIT);
 assert(battery_notices > 0 && battery_notices < 180);
 simulate_battery_failure = false;
 everything_given_back("battery warning");

 /* the save service's own error line reaches the game screen, not only the Pause card (which may close at once) */
 card_notice_in_play = true;
 card_notices = 0;
 last_notice[0] = 0;
 assert(session(error, sizeof(error), 30) == BB_RUN_QUIT);
 assert(card_notices > 0 && !strcmp(last_notice, "Not saved. Check the SD card."));
 card_notice_in_play = false;
 everything_given_back("card notice");

 abort_rewind = true;
 assert(session(error, sizeof(error), 10) == BB_RUN_FAILED);
 assert(poisoned && !made_continue && !frames_run);
 assert(!strcmp(error, "Rewind failed. Restart the game to continue."));
 abort_rewind = false;
 everything_given_back("partial rewind");

 /* the picture's texture cannot be allocated: the first picture ends the launch with the memory message */
 texture_ok = false;
 assert(session(error, sizeof(error), 1000) == BB_RUN_FAILED);
 assert(!strcmp(error, message));
 assert(frames_run <= 2 && texture_inits >= 1 && texture_deletes == 0);   /* back to the library at once, nothing deleted that was never made */
 everything_given_back("texture failure");
 texture_ok = true;

 /* no GPU right (HOME close): nothing is made or deleted, and the launch still ends cleanly */
 rights = false;
 assert(session(error, sizeof(error), 20) == BB_RUN_QUIT);
 assert(texture_inits == 0 && texture_deletes == 0);
 everything_given_back("no gpu right");
 rights = true;

 /* the core runs out of memory in play: the message, at the next frame boundary, everything given back */
 core_fails_in_play = true;
 error[0] = 0;
 assert(session(error, sizeof(error), 1000) == BB_RUN_FAILED);
 assert(!strcmp(error, message) && frames_run == 3 && !made_continue);   /* no Continue point from a session cut short */
 everything_given_back("core out of memory");
 core_fails_in_play = false;

 /* the memory ran out outside a frame (a pause action, a state load) and the loop ended for another reason: still the
  * message and no Continue point */
 core_fails_after_loop = true;
 error[0] = 0;
 assert(session(error, sizeof(error), 5) == BB_RUN_FAILED);
 assert(!strcmp(error, message) && !made_continue);
 everything_given_back("core out of memory after the loop");
 core_fails_after_loop = false;

 /* a cheat saved as on that the core's memory refuses at the start stays off (saved), with the notice; the game runs */
 static const char refused_line[] = "Not enough memory for this cheat, so it stays off.";
 fake_cheats = true, refused_calls = 0, last_notice[0] = 0;
 unsigned leaves_before = cheat_leaves;
 refused_script[0] = 1u << 1, refused_script[1] = 0;   /* the second enabled cheat */
 error[0] = 0;
 assert(session(error, sizeof(error), 10) == BB_RUN_QUIT && !error[0]);
 assert(fake_on[0] && !fake_on[1] && fake_on[2] && !strcmp(last_notice, refused_line));
 assert(cheat_leaves == leaves_before + 1);   /* the launch lets go of the player's file once */
 everything_given_back("cheat refused at the start");
 /* switched on in play and refused: it goes off again with the notice (the first enabled one of the re-apply is the
  * refused one here) */
 last_notice[0] = 0, refused_calls = 0;
 refused_script[0] = 1u << 1, refused_script[1] = 0;   /* "Two" is the second enabled cheat once it is on again */
 cheat_toggle(1);
 assert(fake_on[0] && !fake_on[1] && fake_on[2] && !strcmp(last_notice, refused_line));
 /* nothing refused: nothing changes, no notice */
 last_notice[0] = 0, refused_calls = 0, refused_script[0] = 0;
 cheat_toggle(2);
 assert(!fake_on[2] && !last_notice[0]);
 assert(cheat_leaves == leaves_before + 1);   /* switches made in play keep the list and the view of the open cheats screen */
 fake_cheats = false;

 /* a damaged battery or clock file with no good copy: the player is asked; Back returns to the shelf (a quit, no error,
  * nothing left open), Start empty / Start over runs the game; the question is cleared after the save files are read */
 for(int which = 1; which <= 2; ++which) {
  damage_case = which, damage_questions = 0, damage_answer = BB_DAMAGE_BACK;
  snprintf(error, sizeof(error), "stale");
  went_back = 0;
  assert(session(error, sizeof(error), 10) == BB_RUN_QUIT && !error[0] && damage_questions == 1 && !frames_run);
  assert(!damage_ask_now && went_back == 1);   /* Back: the Continue picture, last game and play log stay as they were */
  everything_given_back("damaged save, Back");
  damage_questions = 0, damage_answer = BB_DAMAGE_EMPTY;
  went_back = 0;
  assert(session(error, sizeof(error), 10) == BB_RUN_QUIT && !error[0] && damage_questions == 1 && frames_run >= 10);
  assert(!damage_ask_now && !went_back);   /* the game ran: it is recorded as played */
  everything_given_back("damaged save, start empty");
 }
 damage_case = 0;

 /* the Quick load hotkey while fast forwarding: fast forward ends there, as after the pause menu (bb_speed_pause) */
 quick_load_once = true, speed_pauses = quick_loads = 0;
 assert(session(error, sizeof(error), 10) == BB_RUN_QUIT && !error[0]);
 assert(quick_loads == 1 && speed_pauses == 1);
 everything_given_back("quick load");

 /* and the runner is reusable afterwards */
 error[0] = 0;
 assert(session(error, sizeof(error), 10) == BB_RUN_QUIT && !error[0]);
 everything_given_back("after");
 #ifdef BB_RETRO_LAYERED_PICTURE
 /* With 3D: every entry point that uploads the newest picture outside a present closes its frame before the next
  * prepare or the release (a render target deleted inside an open frame panics on the console). Odd frames are
  * skipped and deferred, so each flush really uploads. */
 bb_retro_ctr_stereo(&fake_stereo);
 skip_alternate = true;
 static const char *const names[] = {"skipped frames then quit (Continue picture)", "postcard", "quick save / pause card", "HOME and sleep"};
 for(int e = ENTRY_NONE; e <= ENTRY_SUSPEND; ++e) {
  entry_point = e, prepares = releases = entry_uploads = pause_calls = resume_calls = 0, error[0] = 0;
  assert(session(error, sizeof(error), 40) == BB_RUN_QUIT && !error[0]);
  assert(prepares >= 40 && releases == 1 && made_continue && !in_frame);
  assert(e == ENTRY_NONE || entry_uploads >= 15);   /* each entry really uploaded the deferred picture */
  if(e == ENTRY_SUSPEND)assert(pause_calls && pause_calls == resume_calls);
  everything_given_back(names[e]);
 }
 entry_point = ENTRY_NONE;
 /* the picture texture cannot be made: upload_now opened the frame and must close it before the release */
 texture_ok = false, releases = 0;
 assert(session(error, sizeof(error), 1000) == BB_RUN_FAILED);
 assert(releases == 1 && !in_frame);
 everything_given_back("3D texture failure");
 texture_ok = true, skip_alternate = false;
 /* Fast forward is not normal play for the 3D cadence: no right eye, no measurement. */
 ff_on = skip_alternate = true, prepares = normal_prepares = 0, error[0] = 0;   /* Game Boy defers skipped pictures */
 assert(session(error, sizeof(error), 40) == BB_RUN_QUIT && !error[0]);
 assert(prepares >= 40 && normal_prepares == 0);
 ff_on = skip_alternate = false;
 everything_given_back("fast forward with 3D");
 /* HOME -> Close as the loop ends, GSP rights kept or already given up: the session end gives the textures back and
  * submits, waits for and opens nothing (no Continue picture, no frame boundary). */
 for(int gone = 0; gone < 2; ++gone) {
  close_at_end = true, rights_go = gone, gpu_after_close = 0, releases = 0;
  bb_run_result r = session(error, sizeof(error), 40);
  assert(r == BB_RUN_QUIT || r == BB_RUN_FAILED);
  assert(closing && gpu_after_close == 0 && releases == 1);
  everything_given_back(gone ? "closing, rights gone" : "closing, rights kept");
  close_at_end = closing = false, rights = true, error[0] = 0;
 }
 /* Start with a successful pair. Then close from inside the next left
  * flush or right upload. No later eye or frame starts. */
 pair_available = true;
 for(int point = CLOSE_LEFT_FLUSH; point <= CLOSE_RIGHT_UPLOAD; ++point){
  close_point = point;
  pair_uploads = stereo_draws = present_calls = gpu_after_close = 0;
  assert(session(error, sizeof(error), 40) == BB_RUN_QUIT);
  assert(closing && !gpu_after_close && !in_frame && !abandoned);
  assert(pair_uploads == (point == CLOSE_LEFT_FLUSH ? 1u : 2u));
  assert(present_calls == 1 && stereo_draws == 2 * present_calls);
  everything_given_back("active close during a paired frame");
  closing = false;
 }
 /* Each eye draws its own texture: left the left one, right the right one, the flat view (no 3D) the flat picture. */
 close_point = CLOSE_NONE;
 drawn[0] = drawn[1] = drawn[2] = NULL;
 assert(session(error, sizeof(error), 40) == BB_RUN_QUIT && !error[0]);
 assert(drawn[0] == &left_eye && drawn[2] == &right_eye && drawn[1] == &texture);
 everything_given_back("eye routing");
 /* An adapter with no texture for an eye falls back to the flat picture, never a missing one. */
 eyes_missing = true;
 drawn[0] = drawn[1] = drawn[2] = NULL;
 assert(session(error, sizeof(error), 40) == BB_RUN_QUIT && !error[0]);
 assert(drawn[0] == &texture && drawn[1] == &texture && drawn[2] == &texture);
 eyes_missing = false;
 everything_given_back("eye textures missing");
 /* The last submitted pair still has a reader when close arrives. Its
  * memory belongs to process teardown until GPU completion is known. */
 close_point = CLOSE_NONE;
 close_at_end = reader_blocked = true;
 assert(session(error, sizeof(error), 1) == BB_RUN_QUIT);
 assert(closing && abandoned && pending_reader && open_now.textures == 1 && texture_deletes == 0);
 close_at_end = reader_blocked = pending_reader = abandoned = closing = false;
 C3D_TexDelete(reader_texture);   /* fake process teardown */
 everything_given_back("unretired GPU reader");
 close_point = CLOSE_NONE;
 bb_retro_ctr_stereo(NULL);
 puts("shared CTR runner with 3D: no frame open at prepare or release after quit, postcard, quick save, HOME, skipped frames or a texture failure; fast forward is not normal play; closing gives back without GPU calls PASS");
 #endif
 puts("shared CTR runner: texture failure and core out-of-memory end with the message, everything given back; a refused cheat stays off with its notice; a damaged save asks, Back is a quit PASS");
 return 0;
}
