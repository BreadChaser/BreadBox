#define _GNU_SOURCE   // strcasestr
#include "app_version.h"
#include "bottom_dim.h"
#include "ht_trace.h"
#include "app_policy.h"
#include "page_turn.h"
#include "safefile.h"
// BreadBox entry point.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "theme.h"
#include "icons.h"
#include "app_paths.h"
#include "cold_code.h"
#include "bb_loading.h"
#include "app_log.h"
#include "app_config.h"
#include "last_picture.h"
#include "bb_pause.h"
#include "bb_platform.h"
#include "platform_video.h"
#include "video_close.h"
#include "core_hooks.h"
#include "dev_switches.h"
#include "clip.h"
#include "dsp_firmware.h"
#include "app_input.h"
#include "presets.h"
#include "ui_pause.h"
#include "ui.h"
#include "r15_screens.h"
#include "ui_words.h"
#include "library.h"
#include "covers.h"
#include "uisound.h"
#include "libui.h"
#include "playlog.h"
#include "home.h"
#include "home_presentation.h"
#include "games_dir.h"
#include "bb_setup.h"
#include "boxart.h"
#include "theme_pack_io.h"
#include "theme_assets_io.h"
#include "r15_ui_io.h"
#include "bb_slot_ui_io.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "save_slots_overlay.h"
#include "bb_progress_owner.h"   /* the launch request */
#include "bb_after_game.h"
#endif
void covers_worker_bind(void);
#include "browser.h"
#include "app_main.h"
#ifdef BB_OLDMODE
#include "bb_oldmode.h"
#endif
#include "breadbox_import.h"
#include "welcome.h"
#include "whatsnew.h"
#include "icons.h"
#include "room.h"
#include "scene.h"
#include "bb_registry.h"
#include "system_3d.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
int breadbox_systems_run(char *, size_t, unsigned *slot);   /* the game and the card's slot (0: the Active slot) */
const char *bb_slot_ui_failure(int result);   /* the Save Slots screen's words for a slot action that did not happen */
#else
int breadbox_systems_run(char *, size_t);
#endif
void breadbox_played_system(const bb_system_t *system,const char *path);
void room_walls_game_ended(const bb_system_t *system,const char *path,const char *title);
#include "bb_forwarder_app.h"
#include "library_model.h"
#include "bb_index.h"
#include "bb_save.h"
#include "postcard_files.h"
#include "bb_card_postcards.h"
#include "resident_module.h"
#include "home_image.h"
#include "ingame_image.h"
#include "bb_update.h"
#include "bb_update_phase.h"
#include "bb_datapack.h"
#include "devtools.h"
#include "devnet.h"
#include "bb_memory_mode.h"
#include "clip.h"
#include "../../core/plugins/gpu_pica/gpu_pica_debug.h"
#include "../../core/plugins/gpu_pica/gpu_pica.h"

// Main thread stack; the core warns below 1MB (dynarec recursion).
u32 __stacksize__ = 0x100000;

// Replaces libctru's heap setup (same steps, libctru 2.6). The default hands
// nearly all free memory to the heaps; we size them from what this console
// actually gives us (~124MB on New 3DS, far less on Old 3DS) and leave a
// reserve so the core can map PS1 RAM/BIOS/LUTs at fixed addresses, which
// makes the dynarec's memory accesses much faster.
extern u32 __ctru_heap, __ctru_heap_size, __ctru_linear_heap, __ctru_linear_heap_size;
extern char *fake_heap_start, *fake_heap_end;
void mappableInit(u32 addrMin, u32 addrMax);

#define MB (1024 * 1024)

void __system_allocateHeaps(void)
{
	Handle reslimit = 0;
	s64 max_commit = 0, cur_commit = 0;
	ResourceLimitType type = RESLIMIT_COMMIT;

	if (R_FAILED(svcGetResourceLimit(&reslimit, CUR_PROCESS_HANDLE)))
		svcBreak(USERBREAK_PANIC);
	svcGetResourceLimitLimitValues(&max_commit, reslimit, &type, 1);
	svcGetResourceLimitCurrentValues(&cur_commit, reslimit, &type, 1);
	svcCloseHandle(reslimit);

	bb_memory_setup_heaps((u32)(max_commit - cur_commit), (u32)max_commit);

	if (R_FAILED(svcControlMemory(&__ctru_heap, OS_HEAP_AREA_BEGIN, 0x0, __ctru_heap_size,
			MEMOP_ALLOC, MEMPERM_READ | MEMPERM_WRITE)))
		svcBreak(USERBREAK_PANIC);
	if (R_FAILED(svcControlMemory(&__ctru_linear_heap, 0x0, 0x0, __ctru_linear_heap_size,
			MEMOP_ALLOC_LINEAR, MEMPERM_READ | MEMPERM_WRITE)))
		svcBreak(USERBREAK_PANIC);
	mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);

	fake_heap_start = (char *)__ctru_heap;
	fake_heap_end = fake_heap_start + __ctru_heap_size;
}

// Set when we may use the kernel calls the dynarec needs (Luma3DS gives
// homebrew full SVC access). Without it the core uses the slow interpreter.
int __ctr_svchax;
int g_slow_reason;

const char *slow_mode_notice(bool shortform)
{
	switch (g_slow_reason) {
	case SLOW_EMULATOR:
		return shortform ? "PC emulator: games run slowly" :
			"Running in a PC emulator: fast mode is off, so games run much slower than on a real 3DS.";
	case SLOW_NO_LUMA:
		return shortform ? "Fast mode needs Luma3DS" :
			"Fast mode needs Luma3DS: games will run slowly.";
	}
	return NULL;
}
bool g_new3ds;
bool g_3d_screen;
int g_syscore_pct;   // syscore (core 1) time granted to us, percent

static bool detect_svc_access(void)
{
	s64 out = 0;
	// SystemInfo type 0x10000 is a Luma3DS extension; it errors elsewhere.
	return R_SUCCEEDED(svcGetSystemInfo(&out, 0x10000, 0));
}

// Citra/Azahar answer SystemInfo type 0x20000 ("is emulator"); real consoles
// return an error. Those emulators can't run Luma's cache-flush kernel call,
// so the dynarec's freshly written code goes stale and crashes there.
static bool running_in_emulator(void)
{
	s64 out = 0;
	// Citra reports 1, Azahar 2
	return R_SUCCEEDED(svcGetSystemInfo(&out, 0x20000, 0)) && out > 0;
}

// A failure the player can act on: a title line, then what happened and what to do.
static const ui_button_t error_bar[1] = { { KEY_A, "OK", UI_ICON_CHECK, false } };
static void draw_message(void *ud); /* shared presentation */

static void show_error(const char *msg)
{
	if (!msg[0] || !gspHasGpuRight()) return;
	bottom_dim_resume_for(BD_NOTICE);
	log_printf("error: %s\n", msg);
	ui_page_navigate(PAGE_NOTICE_OPEN);
	bool released = false;
	while (aptMainLoop() && gspHasGpuRight()) {
		dev_tick_keys();   // remote ui-key and shot still answer here
		input_poll();
		u32 k = r15_bar_card_touch(error_bar, 1, false, 0, NULL, input_keys_down());
        k=ui_swap_keys(k,UI_SWAP_MENU);
		if (released && (k & (KEY_A | KEY_B))) { ui_page_navigate(PAGE_ERROR_BACK); break; }
		if (!(input_keys_held() & (KEY_A | KEY_B | KEY_TOUCH)))
			released = true;
		if (!video_gpu_poll_idle()) { svcSleepThread(1000000LL); continue; }
		ui_begin();
		ui_page_present(false, ui_menu_top, draw_message, (void *)msg);
	}
}

// Diagnostic switches, passed as arguments (3dslink ... -- nonet nosound):
// each turns one subsystem off so a problem can be bisected without
// rebuilding.
float sw_slider = -1;   // test: pretend the 3D slider is here
int sw_stereo = -1;     // test: 3D mode 0/1/2 instead of the setting (New 3DS)
bool sw_prof;           // log where frame time goes, once a second
bool sw_stats;          // log fps and renderer counters once a second (no timers)
bool sw_o3ds;           // test: behave like an Old 3DS (settings not saved)
bool sw_ff;
bool sw_pmuphase, sw_pmuclass;
bool sw_fs3;            // test: Old 3DS auto frameskip may skip up to 3 in a row
bool sw_fs1;            // test: force frameskip, every other frame
bool sw_noskip;         // test: no frameskip (benchmarks)
bool sw_nosputhread;    // test: Old 3DS: sound mixing on the main core
bool sw_acap;           // test: log a checksum of 10s of the core's audio, from frame 60
char sw_opt[8][48];     // test: o:<option>=<value> (pcsx_rearmed_ left out), up to 8
char sw_cdra[8];        // test: Old 3DS: CD read-ahead sectors (on the syscore)
char sw_clock[8];       // test: emulated PS1 CPU clock (pcsx_rearmed_psxclock), e.g. 40
int sw_gldbg;           // test: renderer diagnostics (gpu_pica_debug.h)
char sw_game[64];       // test: start the first library game whose title contains this
int sw_vramdump;         // test: dump PS1 VRAM this many frames after the game starts
int sw_pmu0 = -1, sw_pmu1 = -1;   // test: ARM11 performance counter events (pmu=AA,BB, hex)
int sw_autosave_test BB_LATE_BSS;    // test (BB_AUTOSAVE_TEST builds): periodic auto-save every N s into slot 9, also in remote games; always 0 otherwise
int sw_state = -1;       // test: load this save state slot when the game starts (state0, state=N)
bool sw_nogputhread;
bool sw_gpu_async = true;
bool sw_gpu_flush = true;
bool sw_aa;              // test: Old 3DS: gameplay supersampled too
#ifdef BB_SD_LAG
unsigned sw_sdlag_ms;
#endif
bool sw_csnd, sw_nonet, sw_nosound, sw_noirrst, sw_noaa, sw_nolcd, sw_nocovers, sw_sfxlog, sw_framelog;

bool sw_wsbundle = true;
int sw_wsscreen = -1;

extern int psx3d_idle_skip;
extern int gs_defer, gs_cap_auto;

// Release builds (BB_DEV_REMOTE=0) obey none of them, whether from the launch arguments or
// switches.txt: startup_switches is the one way in. A HOME Menu shortcut is not a switch
// (bb_forwarder_receive), so it starts its game in every build.
#if BB_DEV_REMOTE
static void parse_switches(int argc, char **argv)
{
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "nonet")) sw_nonet = true;
		else if (!strcmp(a, "csnd")) sw_csnd = true;   // test the no-firmware sound path
		else if (!strncmp(a, "slider=", 7)) sw_slider = strtof(a + 7, NULL);
		else if (!strncmp(a, "stereo=", 7)) sw_stereo = atoi(a + 7);
		else if (clip_switch(a)) {}
        else if (bb_system_switch(a)) {}
		else if (!strcmp(a, "prof")) sw_prof = true;
		else if (!strcmp(a, "stats")) sw_stats = true;
		else if (!strcmp(a, "wsbundle=on")) sw_wsbundle = true;
		else if (!strcmp(a, "wsbundle=off")) sw_wsbundle = false;
		else if (!strcmp(a, "wsscreen=4:3")) sw_wsscreen = 0;
		else if (!strcmp(a, "wsscreen=stretch")) sw_wsscreen = 1;
		else if (!strcmp(a, "wsscreen=wide")) sw_wsscreen = 2;
		else if (!strcmp(a, "o3ds")) sw_o3ds = true;
		else if (!strcmp(a, "fs1")) sw_fs1 = true;
		else if (!strcmp(a, "pmuclass=on")) sw_pmuclass = true;
		else if (!strcmp(a, "pmuclass=off")) sw_pmuclass = false;
		else if (!strcmp(a, "pmurender=on")) sw_pmuphase = true;
		else if (!strcmp(a, "pmurender=off")) sw_pmuphase = false;
		else if (!strcmp(a, "ff=on")) sw_ff = true;
		else if (!strcmp(a, "ff=off")) sw_ff = false;
		else if (!strcmp(a, "fs3")) sw_fs3 = true;
		else if (!strcmp(a, "idle=off")) psx3d_idle_skip = 0;
		else if (!strcmp(a, "idle=on")) psx3d_idle_skip = 1;
		else if (!strcmp(a, "stcap=main")) gs_defer = gs_cap_auto = 0;   // test: Real 3D's capture on the main thread
		else if (!strcmp(a, "stcap=gpu")) gs_defer = 1, gs_cap_auto = 0;
		else if (!strcmp(a, "stcap=auto")) gs_cap_auto = 1;
		else if (!strcmp(a, "noskip")) sw_noskip = true;
		else if (!strcmp(a, "nogputhread")) sw_nogputhread = true;
		else if (!strcmp(a, "gputhread")) sw_nogputhread = false;
		else if (!strcmp(a, "nosputhread")) sw_nosputhread = true;
		else if (!strcmp(a, "acap")) sw_acap = true;
		else if (!strcmp(a, "renderer=gpu")) { /* legacy key: GPU only */ }
		else if (!strcmp(a, "state0")) sw_state = 0;
		else if (!strncmp(a, "state=", 6)) sw_state = atoi(a + 6);
#ifdef BB_AUTOSAVE_TEST
		else if (!strncmp(a, "autosavetest=", 13)) sw_autosave_test = atoi(a + 13);
#endif
		else if (!strcmp(a, "rtt=old")) sw_gldbg = (sw_gldbg | PICA_DEBUG_RTT_OLD) & ~PICA_DEBUG_RTT_NEW;
		else if (!strcmp(a, "rtt=new")) sw_gldbg = (sw_gldbg & ~PICA_DEBUG_RTT_OLD) | PICA_DEBUG_RTT_NEW;
		else if (!strcmp(a, "rtt=auto")) sw_gldbg &= ~(PICA_DEBUG_RTT_OLD | PICA_DEBUG_RTT_NEW);
		else if (!strcmp(a, "rttcache=old")) sw_gldbg |= PICA_DEBUG_NO_REGION_CACHE;
		else if (!strcmp(a, "rttcache=new")) sw_gldbg &= ~PICA_DEBUG_NO_REGION_CACHE;
		else if (!strcmp(a, "submitstate=old")) pica_submit &= ~PICA_SUBMIT_STATE;
		else if (!strcmp(a, "submitstate=new")) pica_submit |= PICA_SUBMIT_STATE;
		else if (!strcmp(a, "submitclip=old")) pica_submit &= ~PICA_SUBMIT_CLIP;
		else if (!strcmp(a, "submitclip=new")) pica_submit |= PICA_SUBMIT_CLIP;
		else if (!strcmp(a, "submittex=old")) pica_submit &= ~PICA_SUBMIT_TEX;
		else if (!strcmp(a, "submittex=new")) pica_submit |= PICA_SUBMIT_TEX;
		else if (!strcmp(a, "pica_prims_old")) pica_prims = 0;
		else if (!strcmp(a, "pica_prims_fast")) pica_prims = 7;
		else if (!strcmp(a, "pica_prims_copy")) pica_prims |= 1;
		else if (!strcmp(a, "pica_prims_clip")) pica_prims |= 2;
		else if (!strcmp(a, "pica_prims_round")) pica_prims |= 4;
		else if (!strcmp(a, "skipgate=old")) psx3d_skipgate = 0;
		else if (!strcmp(a, "skipgate=new")) psx3d_skipgate = 1;
		else if (!strcmp(a, "texmemo=old")) pica_texmemo = false;
		else if (!strcmp(a, "texmemo=new")) pica_texmemo = true;
		else if (!strcmp(a, "texmask=old")) pica_texmask = false;
		else if (!strcmp(a, "texmask=new")) pica_texmask = true;
		else if (!strncmp(a, "gldbg=", 6)) sw_gldbg = atoi(a + 6);
		else if (!strncmp(a, "vramdump=", 9)) sw_vramdump = atoi(a + 9);
		else if (!strncmp(a, "pmu=", 4)) sscanf(a + 4, "%x,%x", (unsigned *)&sw_pmu0, (unsigned *)&sw_pmu1);
		else if (!strncmp(a, "o:", 2)) {
			for (int k = 0; k < 8; k++)
				if (!sw_opt[k][0]) { snprintf(sw_opt[k], sizeof(sw_opt[k]), "%s", a + 2); break; }
		}
		else if (!strncmp(a, "cdra=", 5)) snprintf(sw_cdra, sizeof(sw_cdra), "%s", a + 5);
		else if (!strncmp(a, "clock=", 6)) snprintf(sw_clock, sizeof(sw_clock), "%s", a + 6);
		else if (!strncmp(a, "game=", 5)) snprintf(sw_game, sizeof(sw_game), "%s", a + 5);
		else if (!strcmp(a, "nosound")) sw_nosound = true;
		else if (!strcmp(a, "sfxlog")) sw_sfxlog = true;
		else if (!strcmp(a, "framelog")) sw_framelog = true;
#ifdef BB_SD_LAG
		else if (!strncmp(a, "sdlag=", 6)) sw_sdlag_ms = (unsigned)atoi(a + 6);
#endif
		else if (!strcmp(a, "noirrst")) sw_noirrst = true;
		else if (!strcmp(a, "noaa")) sw_noaa = true;
		else if (!strcmp(a, "gpuasync")) sw_gpu_async = true;
		else if (!strcmp(a, "nogpuasync")) sw_gpu_async = false;
		else if (!strcmp(a, "gpuflush")) sw_gpu_flush = true;
		else if (!strcmp(a, "nogpuflush")) sw_gpu_flush = false;
		else if (!strcmp(a, "aa")) sw_aa = true;
		else if (!strcmp(a, "nolcd")) sw_nolcd = true;
		else if (!strcmp(a, "nocovers")) sw_nocovers = true;
		else if (!strcmp(a, "minimal"))
			sw_nonet = sw_nosound = sw_noirrst = sw_noaa = sw_nolcd = sw_nocovers = true;
	}
}

void debug_parse_switch(const char *word)
{
	char *argv[2] = {NULL, (char *)word};
	parse_switches(2, argv);
}

// Developer switches for consoles started from the HOME Menu instead of 3dslink.
static void parse_switch_file(void)
{
	FILE *f = fopen(BBP_SWITCHES_FILE, "r");   // BreadBox's own file only; PSX3D's is never read
	if (!f)
		return;
	char word[384];
	while (fscanf(f, "%383s", word) == 1) {
		// Control/install permission is granted only by the on-card file.
		if (!strcmp(word, "bench-exit=home")) dev_bench_home = true;
		else if (!strcmp(word, "remote")) dev_remote = true;
		else if (!strncmp(word, "token=", 6)) snprintf(dev_token, sizeof(dev_token), "%.95s", word + 6);
		else if (!strncmp(word, "update=", 7)) snprintf(dev_update_url, sizeof(dev_update_url), "%.255s", word + 7);
		else if (!strcmp(word, "bench")) dev_bench = true;
#ifdef BB_OLDMODE
		bb_oldmode_startup_word(word);
#endif
		char *argv[2] = { NULL, word };
		parse_switches(2, argv);
	}
	fclose(f);
	dev_authorize();
}

static void startup_switches(int argc, char **argv)
{
	parse_switches(argc, argv);
	parse_switch_file();
}
#else
void debug_parse_switch(const char *word) { (void)word; }
static void startup_switches(int argc, char **argv) { (void)argc; (void)argv; }
#endif

float slider_get(void)
{
	return sw_slider >= 0 ? sw_slider : osGet3DSliderState();
}

// A game starts: the menus' pictures give their memory to it first.
static char launch_error[384];
#ifdef BB_REFUSAL_REASONS
/* A system that knows why it refuses its own kind of file says so (Game Boy builds); weak: undefined elsewhere. */
const char *bb_launch_refusal(const char *path) __attribute__((weak));
BB_MENU_CONST static const char refusal_line[]="Could not start the game\n%s";   /* in the gaps: the shipping string pool stays */
#endif
static BB_MENU_TEXT_CONST const char forwarder_missing[] =
 "Game not found\nCheck that the game is in your BreadBox library.";
static bool start_game(const char *path, const char *save_name, const char *title, bool resume
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	, unsigned slot)   /* Save Slots: a launch's own request carries its slot (start_game_slot below) */
#else
	)
#endif
{
 bool ok=false;
 launch_error[0]=0;
 bb_loading_begin(title,path);
 bb_loading_tick(false);
 /* Drain before a probe or identify can wait behind a stalled SD writer. */
 if(!bb_launch_drain(path)){
  const char *why=bb_launch_wait_error();
  if(why)snprintf(launch_error,sizeof(launch_error),"%s",why);
  if(dev_remote_game())dev_game_ended(false);
  goto finished;
 }
 bb_entry entry={0};
 const bb_system_t *system=bb_system_probe_path(path,&entry);
 if(!system) {
  bb_launch_cancel_prepared();
  struct stat st;const bool gone=stat(path,&st)!=0;
  if(gone){   /* only on this failure: a file that is not there is not a damaged one; the stale row goes with a re-scan */
   snprintf(launch_error,sizeof(launch_error),"%s",forwarder_missing);
   if(g_cfg.games_dir[0])bb_index_start(g_cfg.games_dir,true);
  }
  else snprintf(launch_error,sizeof(launch_error),"Could not start the game\n" APP_NAME " can't tell which system this file is for. It may be damaged, or in a format " APP_NAME " doesn't open.");
#ifdef BB_REFUSAL_REASONS
  const char *why=!gone&&bb_launch_refusal?bb_launch_refusal(path):NULL;
  if(why)snprintf(launch_error,sizeof(launch_error),refusal_line,why);
#endif
  if(dev_remote_game())dev_game_ended(false);
  goto finished;
 }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 /* The slot this launch plays: one read-only look, by the probed system (an archive names none). A folder not ready starts
  * nothing and says why; Home's Continue of a slot that is no longer Active starts nothing (Home looks again). */
 bool deferred=system->shell && system->shell->slot_after_open;
 bb_loaded_slot check={bb_save_slots_prelaunch,slot,0};
 int refused=deferred?0:bb_save_slots_prelaunch(system,path,slot);
 if(refused){bb_launch_cancel_prepared();if(refused!=BBG_CHANGED)snprintf(launch_error,sizeof(launch_error),"Could not start the game\n%s",bb_slot_ui_failure(refused));if(dev_remote_game())dev_game_ended(false);goto finished;}
#endif
 /* No cancel target remains once verification has accepted the request. */
 bb_loading_tick(false);
 bb_launch launch={.path=path,.save_name=save_name,.title=title,.slot=BB_SLOT_NONE,.stereo=-1,.remote=dev_remote_game(),.resume=resume};
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(deferred)launch.loaded_slot=&check;
#endif
 if(dev_remote_game()) {launch.slot=bb_remote_slot;launch.stereo=bb_remote_stereo;}
 else launch.postcard=bb_card_postcards_request(path);
 snprintf(launch_error,sizeof(launch_error),"System could not start");
 if(system->identify && !system->identify(path,&entry,&launch.id,launch_error,sizeof(launch_error))) {
  bb_launch_cancel_prepared();
  if(dev_remote_game())dev_game_ended(false);
  goto finished;
 }
 if(!bb_session_begin(system,&launch)) {
  bb_launch_cancel_prepared();
  snprintf(launch_error,sizeof(launch_error),bb_launch_wait_error()?bb_launch_wait_error():(system->models & (g_new3ds?BB_MODEL_NEW:BB_MODEL_OLD))?"Could not start the game\nNot enough memory to start this system.":UI_NEW_3DS_REQUIRED);
#ifdef BB_REMOTE_RUN_FAILED_REPLY
  if(dev_remote_game() && dev_reply_load_failure(launch_error))goto finished;
#endif
  if(dev_remote_game())dev_game_ended(false);
  goto finished;
 }
 if(resume)bb_system_resume(path,true);
 bb_pause_quit_clear();   /* the Quit mark is this run's alone, whichever system runs it */
 bb_loading_tick(false);
 bb_card_postcards_scope(launch.postcard);
 bb_run_result result=system->run(&launch,launch_error,sizeof(launch_error));
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(check.refusal){
  result=BB_RUN_FAILED;
  if(check.refusal==BBG_CHANGED)launch_error[0]=0;
  else snprintf(launch_error,sizeof(launch_error),"Could not start the game\n%s",bb_slot_ui_failure(check.refusal));
 }
#endif
#ifdef BB_REMOTE_RUN_FAILED_REPLY
 if(result==BB_RUN_FAILED && dev_remote_game())dev_reply_load_failure(launch_error);
#endif
 if(resume)bb_system_resume(path,false);
 bool played=!bb_continue_went_back_take();   /* Back at the Continue question: nothing changed */
 if(played && result!=BB_RUN_FAILED)breadbox_played_system(system,path);   /* a game that did not start leaves the Collection where it was */
 /* the room's TV shows where you left off: systems without a Continue picture of
  * their own (the shared save service) leave their last frame on the top screen */
 if(played && result!=BB_RUN_FAILED && system->save && !bb_exit_abandoned() && video_gpu_accepting() && !bb_pause_last_picture(path))
  bb_last_picture_from_screen(path);   /* also remote-started; quit from the pause card: the game's own frame */
 bb_session_end();
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 { extern void bbp_session_end(void); bbp_session_end(); }   /* the game's reservation, once its saves are drained */
#endif
 bb_launch_cancel_prepared();
 if(played && result!=BB_RUN_FAILED) {
  ui_page_navigate(PAGE_REVEAL_COLLECTION);
  room_walls_game_ended(system,path,title);
 }   /* the room's corkboard: this game's new postcards and its ticket */
 ok=result!=BB_RUN_FAILED;
finished:
 bb_loading_end();
 bb_card_postcards_clear();
 return ok;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* One launch: its request (slot 1..3, or 0 for the Active slot) lives exactly as long as this call. */
static bool start_game_slot(const char *path, const char *save_name, const char *title, bool resume, unsigned slot)
{
 bbp_launch_begin(slot);
 bool ok=start_game(path,save_name,title,resume,slot);
 const char *warning=bbp_launch_end();   /* every exit: nothing of the request reaches another launch */
 if(!ok && warning)snprintf(launch_error,sizeof(launch_error),"Could not start the game\n%s",warning);
 return ok;
}
#define start_game(path,save_name,title,resume) start_game_slot(path,save_name,title,resume,0)
#define START_GAME_SLOT(path,save_name,title,resume,slot) start_game_slot(path,save_name,title,resume,slot)
static unsigned card_slot;   /* the slot the Collection's game card handed back with the path (0: the Active slot) */
#define SYSTEMS_RUN(path,cap) (card_slot = 0, breadbox_systems_run(path, cap, &card_slot))
#else
static const unsigned card_slot=0;
#define SYSTEMS_RUN(path,cap) breadbox_systems_run(path, cap)
#define START_GAME_SLOT(path,save_name,title,resume,slot) start_game(path,save_name,title,resume)
#endif

static void start_card_game(const char *path,unsigned slot)
{
 (void)slot;
 dev_local_game();
 bool started=START_GAME_SLOT(path,NULL,NULL,false,slot);
 if(!started && !dev_remote_game())show_error(launch_error);
}

static BB_MENU_TEXT_CONST const char forwarder_memory[] =
 "Wrong memory mode\nOpen BreadBox directly.\nOn the game card, choose\nHome Menu shortcut,\nthen Save changes.";
static BB_MENU_TEXT_CONST const char forwarder_invalid[] =
 "Could not open the shortcut\nCreate it again in BreadBox.";
static BB_MENU_TEXT_CONST const char forwarder_unlisted[] =
 "Could not list your games\nCheck your games folder in BreadBox.";
static BB_MENU_TEXT_CONST const char forwarder_discs[] =   /* the Collection's own words for this */
 "Can't start this game\n" BB_LIBRARY_LAUNCH_DISCS;

// Cold startup state uses the padding before the fixed TLS block.
static bb_forwarder_launch *boot_forwarder BB_MENU_BSS;
static bb_forwarder_boot boot_shortcut BB_MENU_BSS;
static bool boot_forwarder_finished BB_MENU_BSS;

static bool first_scan BB_MENU_BSS, no_index BB_MENU_BSS;

static BB_MENU_CODE void startup_picture(void)
{
 extern bool theme_assets_sync_active(void) __attribute__((weak));
 if(theme_assets_sync_active)theme_assets_sync_active();
 bb_forwarder_launch launch;
 boot_shortcut=bb_forwarder_receive(&launch);
 if(boot_shortcut==BB_FW_BOOT_READY){
  boot_forwarder=malloc(sizeof(*boot_forwarder));
  if(boot_forwarder){
   *boot_forwarder=launch;
   bb_loading_begin(NULL,(const char *)launch.arg+BB_FORWARDER_PATH_OFFSET);
  }
  else boot_shortcut=BB_FW_BOOT_BAD;
 }
}

/* Quit and a wrong process limit end the session at the console's HOME
 * Menu. Never offer the library with a degraded grant. Other failures
 * and cancellations return to BreadBox's own Home. */
static BB_MENU_CODE bool run_forwarder(void)
{
 char path[PATH_LEN];
 // New Legacy and Prod both report APPMEMTYPE 6. Check the actual commit limit.
 unsigned expected=(g_new3ds?124u:bb_forwarder_package_old_mib())*1024u;
 unsigned actual=bb_memory_limits()->region_kib;
 log_kept("forwarder: process limit %uK, expected %uK\n",actual,expected);
 if(!expected || actual!=expected){
  free(boot_forwarder);
  boot_forwarder=NULL;
  bb_loading_end();
  if(!aptShouldClose())show_error(forwarder_memory);
  return true;
 }
 if(boot_shortcut==BB_FW_BOOT_BAD){
  show_error(forwarder_invalid);
  return false;
 }
 bb_forwarder_resolution resolved=BB_FW_RESOLVE_CANCELED;
 bb_forwarder_wait_begin(boot_forwarder);
 while(!bb_forwarder_wait_canceled()){
  if(bb_games_dir_discover_poll()!=BB_GAMES_DIR_CHECKING){
   resolved=bb_forwarder_resolve(boot_forwarder,path,sizeof(path));
   break;
  }
  svcSleepThread(1000000);
 }
 bb_forwarder_wait_begin(NULL);
 free(boot_forwarder);
 boot_forwarder=NULL;
 if(resolved!=BB_FW_RESOLVE_OK){
  bb_loading_end();
  const char *why=resolved==BB_FW_RESOLVE_MISSING?forwarder_missing:resolved==BB_FW_RESOLVE_UNLISTED?forwarder_unlisted:
   resolved==BB_FW_RESOLVE_UNWRITTEN?forwarder_discs:NULL;
  if(why && !aptShouldClose())show_error(why);
  return false;
 }
 dev_local_game();
 if(start_game(path,NULL,NULL,false))return bb_pause_quit_chosen();
 if(!dev_remote_game())show_error(launch_error);
 return false;
}

static BB_MENU_CODE const char *startup_autostart(void)
{
 if(boot_shortcut==BB_FW_BOOT_NORMAL)return bb_system_autostart();
 boot_forwarder_finished=run_forwarder();
 if(!boot_forwarder_finished && !aptShouldClose())home_startup_picture(first_scan);
 return NULL;
}

static BB_MENU_CODE bool startup_menu_running(void)
{
 return !boot_forwarder_finished && bb_platform_menu_running();
}

static BB_MENU_CODE bool open_collection(void)
{
 const char *root=bb_index_collection_root(g_cfg.games_dir);
 if(!*root)return false;
 if(!bb_index_busy() && !bb_index_complete())return library_load(root,false);
 ui_swap_enter();   /* the shelf continues publishing the existing snapshot */
 return true;
}

static u64 boot_t0;
static unsigned boot_seen;   // the table covers the cold start only: closed once the first frame and the music are in it
static bool boot_closed, boot_logging;
static struct { const char *what; unsigned ms; } boot_early[8];   // marks before the log file is open
static int boot_nearly;
static unsigned boot_ms(void) { return (unsigned)((svcGetSystemTick() - boot_t0) / (SYSCLOCK_ARM11 / 1000)); }
void boot_mark(const char *what)
{
	if (boot_closed) return;
	unsigned ms = boot_ms();
	if (!boot_logging && strcmp(what, "log open")) {   // the log is not open yet: kept for it
		if (boot_nearly < 8) boot_early[boot_nearly++] = (typeof(boot_early[0])){ what, ms };
		return;
	}
	if (!boot_logging) {
		boot_logging = true;
		for (int i = 0; i < boot_nearly; i++) log_printf("boot: %s +%u ms\n", boot_early[i].what, boot_early[i].ms);
	}
	boot_seen |= !strcmp(what, "first frame") ? 1 : !strncmp(what, "music", 5) ? 2 : 0;
	boot_closed = boot_seen == 3;
	log_printf("boot: %s +%u ms\n", what, ms);
}

// A thread that did not stop (bb_exit_abandoned: a join timed out, or a system left its
// core running on HOME > Close) must not see anything it can reach freed. libctru's own
// exit after main returns frees plenty before it ends the process: __appExit's service
// teardown (archiveUnmountAll, fsExit, hidExit, aptExit joining APT's thread, srvExit),
// then __libctru_exit's two whole-heap unmaps (the crash after the 16424 update: the NDSP
// thread's stack went with them), envDestroyHandles, __sync_fini. So main ends the process
// here the way that exit's last two steps do (libctru 2.7.0 aptExit:
// APT_PrepareToCloseApplication; __libctru_exit's callback aptExitProcess:
// APT_CloseApplication, which has NS end us, then svcExitProcess), with nothing between:
// the kernel stops every thread before it frees their memory. Back to HOME, never a
// relaunch (the chainload is applied only by aptExit, which does not run).
// Give the remote listener a brief chance to close its socket. A live network
// worker may still be inside libctru, so only clean exit may tear down shared SOC.
// The log writer gets a moment; lines still queued are lost.
// A 3dsx cannot do this: its loader goes on in this process and needs it whole, so there
// main returns with the thread still running, and the loader's heap unmap can fault it.
// That is a known limit of loader builds; the CIA is what ships.
BB_MENU_CONST static const char exit_settings_unwritten[] = "exit: settings NOT written\n";
static bool exit_log_retiring BB_LATE_BSS;
BB_MENU_CODE void bb_platform_exit_terminal(void)
{
	if (!exit_log_retiring) {
		log_begin_exit();
		log_printf("exit: leaving final cleanup to the system\n");
		log_soon();
		svcSleepThread(50000000LL);
	}
	if (envIsHomebrew())
		return;
	devnet_retire_listener();
	APT_PrepareToCloseApplication(true);
	APT_CloseApplication(NULL, 0, 0);
	svcExitProcess();
}

// A teardown that libctru cannot bound (ndspExit and gfxExit join their own
// threads without a timeout) runs on a helper thread; main waits at most timeout.
// Each helper gets its own step (read-only) as its argument: one that has timed out
// may not have started yet, and must still run the step it was given.
typedef struct { void (*fn)(void); } exit_step_t;
static BB_MENU_CODE void exit_romfs_main(void) { (void)romfsExit(); }
static const exit_step_t exit_audio = { uisound_exit }, exit_gpu = { gfxExit };
static const exit_step_t exit_dev BB_MENU_CONST = { dev_shutdown }, exit_log BB_MENU_CONST = { log_close },
                         exit_romfs BB_MENU_CONST = { exit_romfs_main };
PSX3D_COLD static void exit_step_main(void *step) { ((const exit_step_t *)step)->fn(); }
PSX3D_COLD static bool exit_step(const exit_step_t *step, u64 timeout)
{
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	Thread t = threadCreate(exit_step_main, (void *)step, 16 * 1024, prio, -2, false);
	if (!t || threadJoin(t, timeout) != 0)   // a timeout is not R_FAILED
		return false;
	threadFree(t);
	return true;
}

static void start_library_index(void)
{
	bb_setup_arm(first_scan,bb_setup_needs_save_move());
	bb_games_dir_discover_start(false);
	boot_mark("index started");
}

static __attribute__((noipa)) void finish_settings_boot(bool had_config)
{
 config_migrate_touch_side();
 bb_whatsnew_boot(had_config);
 bb_welcome_boot(had_config,config_psx3d_imported && g_cfg.games_dir[0]?PSX_IMPORT_GAMES:0);
}

static bool recover_settings_boot(config_result settings,bool had_config)
{
 settings=config_recovery_prompt(settings);
 if(!bb_platform_menu_running()){
  breadbox_import_shutdown();
  bb_index_shutdown();
  bb_platform_exit_terminal();
  return false;
 }
 if(settings==CONFIG_READ || settings==CONFIG_MISSING)finish_settings_boot(had_config);
 start_library_index();
 return true;
}

static inline __attribute__((always_inline)) void startup_model(void)
{
	APT_CheckNew3DS(&g_new3ds);
	u8 model = CFG_MODEL_2DS;
	if (R_SUCCEEDED(CFGU_GetSystemModel(&model)))
		g_3d_screen = system_3d_screen_model(model, CFG_MODEL_2DS, CFG_MODEL_N2DSXL);
	if (sw_o3ds)
		g_new3ds = false;   // test: Old 3DS code paths at New 3DS clock
	// borrow the syscore: as much as app.rsf allows on Old 3DS (30%), 35% on New
	{
		static const u32 want_o3ds[] = { 80, 70, 60, 50, 40, 35, 30, 25 };
		u32 pct = 0;
		if (g_new3ds) {
			Result rc = APT_SetAppCpuTimeLimit(35);
			log_printf("syscore: set 35 -> %08lx\n", rc);
		} else {
			for (size_t k = 0; k < sizeof(want_o3ds) / sizeof(want_o3ds[0]); k++) {
				Result rc = APT_SetAppCpuTimeLimit(want_o3ds[k]);
				log_printf("syscore: set %lu -> %08lx\n", want_o3ds[k], rc);
				if (R_SUCCEEDED(rc))
					break;
			}
		}
		APT_GetAppCpuTimeLimit(&pct);
		g_syscore_pct = (int)pct;
		log_printf("syscore time: %lu%%\n", pct);
	}
#ifdef BB_OLDMODE
	bb_oldmode_finish_startup();
#endif
	// the menu's helpers off the system core on the Old 3DS (its GPU / screen events wait for
	// our work there): the log's and the later thread on core 0 below the menu, New core 2
	log_writer_start(g_new3ds ? 2 : 0);
	bb_later_place(g_new3ds ? 2 : 0, g_new3ds ? 0x30 : 0x31);
	log_printf("%s 3DS, heap %luMB, linear %luMB (%luMB free)\n", g_new3ds ? "New" : "Old",
		__ctru_heap_size / MB, __ctru_linear_heap_size / MB, linearSpaceFree() / MB);
	bb_memory_mode_init();
}

static BB_MENU_CODE void prepare_storage(void)
{
	no_index = bbp_storage_prepare();
	/* Install the per-family roots before any card can be used. */
	bbp_families_start();
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	extern void bb_progress_cards_install(void), bb_launch_pump_install(void);
	bb_progress_cards_install();
	bb_launch_pump_install();   /* a moved game's comparison on its worker draws the waiting card */
#endif
#if defined(BB_GBA_LUT_PROBE) || defined(BB_IMPORT_RECOVERY_TEST) || defined(BB_UI_FIXTURES)
	mkdir(BBP_DEV_DIR, 0777);
#else
	if (sw_vramdump || clip_enabled)
		mkdir(BBP_DEV_DIR, 0777);
#endif
}

static BB_MENU_CODE void startup_storage(void *unused)
{
	(void)unused;
	bb_boxart_bind();
	if (!sw_nocovers)
		boxart_lists_boot();   // reserve cover records and names before startup allocates menu state
	covers_worker_bind();
	bb_theme_pack_bind();
	bb_theme_assets_bind();
	bb_r15_ui_bind();
	bb_slot_ui_bind();
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	bb_save_slots_launch_bind();   /* launches play the card's slot (bb_progress_owner.c) */
#endif
	bb_bios_bind();
	bb_shelf_color_cache_bind();
	bb_doodle_store_bind();
	prepare_storage();   // lists the app folder once and makes the folders it lacks
	boot_mark("folders");
	log_init();
}

typedef struct {
	config_result settings;
	bool had_config;
} startup_content;

static __attribute__((noinline,section(".bb_menu.text.setup_startup_content")))
void startup_read_content(void *context)
{
	startup_content *out=context;
	/* The startup notebook uses the system font and the default paper while
	 * this worker prepares the saved look and its private artwork. */
	datapack_init();
	extern int theme_pack_scan_sd(void) __attribute__((weak));
	if(theme_pack_scan_sd)theme_pack_scan_sd();
	out->settings=config_load();
	out->had_config=out->settings!=CONFIG_MISSING;
	bb_first_run_set_fresh(!out->had_config && safe_name(APP_LEGACY_PSX3D_ROOT,NULL)==SAFE_NAME_ABSENT);
	if(!out->had_config && (config_psx3d_imported=config_import_psx3d()))
		out->settings=config_load();
	if(out->settings==CONFIG_READ || out->settings==CONFIG_MISSING)
		finish_settings_boot(out->had_config);
	boot_mark("presets + config");
	breadbox_import_init();
	ui_postcard_failure_migrate();
	ui_postcard_failure_restore();
	postcard_recover_toss_tree(BBP_STATES_DIR);
	/* Moved game folders recover any interrupted Toss on first use under their lease (bb_progress_owner.c);
	 * read-only probes fail closed while a Toss journal is present, avoiding an O(N) folder walk at boot. */
	playlog_init();
	libui_init();
	bb_whatsnew_prepare();
	icons_preload();
	boot_mark("icons ready");
}

#include "setup_startup.inc"

static bool sound_unavailable BB_MENU_BSS;

static __attribute__((noinline,section(".bb_menu.text.setup_startup_services")))
void startup_services(void *unused)
{
	(void)unused;
	if(!sw_nocovers) covers_init();
	if (!sw_nosound && !dsp_firmware_ensure())
		log_printf("sound: DSP firmware unavailable at startup\n");
	boot_mark("covers + dsp");
	uisound_init();
	sound_unavailable = !sw_nosound && !uisound_ready();
	boot_mark("sound");
}

/* The content worker has released the theme. A verified shortcut may
 * use the notebook while the sound and cover services start. */
static inline bool start_menu_services(void)
{
 startup_picture();
 if(!startup_wait(startup_services,NULL))return false;
 if(boot_shortcut==BB_FW_BOOT_NORMAL)home_startup_picture(first_scan);
 return true;
}

static BB_MENU_CODE void startup_warn_missing_sound(void)
{
	static const char msg[] BB_MENU_CONST =
		"Sound is off\n" APP_NAME " could not start sound. Check the SD card and dspfirm.cdc in sdmc:/3ds, then restart.";
	if (sound_unavailable)
		show_error(msg);
}

static BB_MENU_CODE void exit_themes(void)
{
	extern void theme_assets_shutdown(void) __attribute__((weak));
	extern void theme_pack_registry_clear(void) __attribute__((weak));
	if (theme_assets_shutdown) theme_assets_shutdown();
	if (theme_pack_registry_clear) theme_pack_registry_clear();
}

int main(int argc, char **argv)
{
 safe_reserve_streams();   // before anything large: the stream table never grows later in the middle of the heap
 ht_init();
	char path[PATH_LEN];
	boot_t0 = svcGetSystemTick();
	startup_switches(argc, argv);
	boot_mark("switches");

	// New 3DS: 804 MHz + L2 cache
#ifdef BB_OLDMODE
	sw_o3ds |= bb_oldmode_begin(dev_remote);
#else
	osSetSpeedupEnable(true);
#endif
	if (!sw_noirrst)
		irrstInit();
	// the core asks cfg:u for the console model to count CPU cores; without
	// it, it assumes one core and never starts its graphics thread
	cfguInit();
	boot_mark("services");

	bool in_emulator = running_in_emulator();
	__ctr_svchax = detect_svc_access();
	if (__ctr_svchax && in_emulator) {
		__ctr_svchax = 0;
		g_slow_reason = SLOW_EMULATOR;
	} else if (!__ctr_svchax)
		g_slow_reason = SLOW_NO_LUMA;

	// defaults.ini (romfs) and the resident executable module live in RomFS.
	// Load the resident module before any folder creation, log open, migration,
	// save, or worker starts so a failed load writes nothing to the SD card.
	romfsInit();
	if (!bb_resident_module_boot() || !bb_home_image_boot() || !bb_ingame_image_boot()) {
		romfsExit();
		cfguExit();
		if (!sw_noirrst)
			irrstExit();
		return 1;
	}
	boot_mark("romfs");

	if (!startup_storage_with_picture()) {
		bb_platform_exit_terminal();
		return 1;
	}
	bb_save_apt_init();   // HOME / sleep wait for the saves queued after a game
	log_printf("" APP_NAME " %s\n", bb_app_version());
	boot_mark("log open");
	startup_model();

	if (in_emulator)
		log_printf("running in Citra/Azahar: dynarec disabled\n");
	log_printf("svc access: %d\n", __ctr_svchax);
	bb_resident_module_log_boot();
	bb_home_image_log_boot();
	bb_ingame_image_log_boot();
	if (sw_stats) {
		// test: how fast the CPU reads and writes normal vs GPU-visible (linear) memory
		const int n = 256 * 1024;
		u32 *bufs[2] = { malloc(n), linearAlloc(n) };
		for (int k = 0; k < 2; k++) {
			volatile u32 *b = bufs[k];
			if (!b)
				continue;
			u64 t0 = svcGetSystemTick();
			for (int r = 0; r < 4; r++)
				for (int i = 0; i < n / 4; i++)
					b[i] = i;
			u64 t1 = svcGetSystemTick();
			u32 sum = 0;
			for (int r = 0; r < 4; r++)
				for (int i = 0; i < n / 4; i++)
					sum += b[i];
			u64 t2 = svcGetSystemTick();
			log_printf("memtest %s: write %.2f MB/s, read %.2f MB/s (%u)\n", k ? "linear" : "heap",
				4.0 * n / ((t1 - t0) / (double)SYSCLOCK_ARM11) / 1e6, 4.0 * n / ((t2 - t1) / (double)SYSCLOCK_ARM11) / 1e6, (unsigned)sum);
		}
		free(bufs[0]);
		if (bufs[1])
			linearFree(bufs[1]);
	}
	log_printf("switches: csnd=%d nonet=%d nosound=%d noirrst=%d noaa=%d nolcd=%d nocovers=%d\n",
		sw_csnd, sw_nonet, sw_nosound, sw_noirrst, sw_noaa, sw_nolcd, sw_nocovers);

	startup_content content;
	if (!startup_wait(startup_read_content,&content)) {
		bb_platform_exit_terminal();
		return 1;
	}
	config_result settings = content.settings;
	bool settings_ready = settings == CONFIG_READ || settings == CONFIG_MISSING;
    home_continue_init();   // the Continue picture kept across games: same place, before any game
    bb_system_init();   // systems reserve their kept lists here, below everything the index and the menu make
    if (settings_ready) start_library_index();
	if (!settings_ready && !recover_settings_boot(settings,content.had_config)) return 0;
	boot_mark("video + ui");
	if (!start_menu_services()) {
		bb_platform_exit_terminal();
		return 1;
	}
	boot_mark("systems");
	dev_init(); startup_warn_missing_sound();
	boot_mark("dev");
    const char *autostart=startup_autostart();

	// BreadBox opens to the main menu (home.c). Its Library is the game library
	// (needs a games folder); Settings > Games folder opens the folder browser,
	// which is where a games folder gets picked.
	// first run: look for the games instead of opening the folder browser
    bool use_library = g_cfg.games_dir[0] != 0; // Home opens while the index worker scans.
#define MAIN_STOP() (!startup_menu_running())
	bool at_home = true;
	for (;;) {
		if (MAIN_STOP()) break;
		if (bb_setup_tick()) goto run_home;
		if(autostart){start_game(autostart,NULL,NULL,false);autostart=NULL;}
		dev_tick(false);
		if (dev_exiting())
			break;
		char remote_save[PATH_LEN], remote_title[PATH_LEN];
		if (dev_next_game(path, remote_save, remote_title)) {
			start_game(path, remote_save[0] ? remote_save : NULL, remote_title, false);
			dev_local_game();   // the library is local again (a batch reapplies its own)
			if (aptShouldClose())
				break;
			continue;
		}
        if (sw_game[0] && g_cfg.games_dir[0]) use_library = library_load(g_cfg.games_dir, false);
        if (MAIN_STOP()) break;
		if (use_library && sw_game[0]) {
			// test: straight into a game ("_" stands for a space in the switch)
			const game_t *picked = NULL;
			char want[64];
			snprintf(want, sizeof(want), "%s", sw_game);
			for (char *c = want; *c; c++)
				if (*c == '_') *c = ' ';
			sw_game[0] = 0;   // once
			for (int i = 0; i < library_count() && !picked; i++)
				if (strcasestr(library_get(i)->title, want))
					picked = library_get(i);
			if (picked && library_launch_path(picked, path, sizeof(path))) {
				log_printf("test: starting %s\n", picked->title);
				dev_local_game();
				if (!start_game(path, picked->cover_key, picked->title, false))
					if(!dev_remote_game())show_error(launch_error);
				if (aptShouldClose())
					break;
				continue;
			}
			if (picked)
				show_error("Could not start the game\n" APP_NAME " could not write the list of this game's discs. Is the SD card full or locked?");
			else
				log_printf("test: no game matches %s\n", want);
		}
		if (at_home) {
		run_home: ;
			home_launch_t hl;
			int h = home_run(use_library, path, sizeof(path), &hl);
            if(bb_update_committed())break;
			if (MAIN_STOP()) break;
			if (h == HOME_QUIT)
				break;
			if (h == HOME_AGAIN)
				continue;
			if (h == HOME_FOLDERS) goto folders;
			at_home = false;   // after a game: the library
			if (h == HOME_LIBRARY) {
                use_library = open_collection();
                if (MAIN_STOP()) break;
				continue;
            }
			dev_local_game();
			if (!START_GAME_SLOT(path, hl.save[0] ? hl.save : NULL, hl.title[0] ? hl.title : NULL, hl.resume, hl.slot))
				if(!dev_remote_game())show_error(launch_error);
			if (aptShouldClose())
				break;
			continue;
		}
        // Completion can follow a cancelled progress screen or a system rescan.
        if (g_cfg.games_dir[0]) {
            bb_index_poll(true);
            use_library = bb_system_total()>0;
        }
		if (use_library
            || (g_cfg.games_dir[0] && !bb_games_dir_gone)
        ) {
			int r = SYSTEMS_RUN(path, sizeof(path));
			if (MAIN_STOP()) break;
			if (r == 3) continue;
			if (r == 5) { use_library = false; continue; }   // a rescan found nothing: the empty-library screen
			if (r == 4) { at_home = true; continue; }
			if (r == 0) {
				if (!aptShouldClose()) { at_home = true; continue; }   // Start closes the library screen: back in the room, the app stays
				break;
			}
			if (r == 2) goto folders;
		} else {
			// no games yet: how to add them (B main menu, Y folder browser)
			int e = home_empty_library_run();
			if (MAIN_STOP()) break;
			if (e == 0)
				break;
			if (e == 1) { at_home = true; continue; }
			if (e == 3) {
				use_library = g_cfg.games_dir[0] && library_load(g_cfg.games_dir, false);
				if (MAIN_STOP()) break;
				continue;
			}
			goto folders;
		}
		start_card_game(path,card_slot);
		if (aptShouldClose()) break;
		continue;

	folders:
		// The browser remembers the folder and picked row. Retry there after
		// the error dialog. A successful launch still returns to the library.
		for (;;) {
			bool picked_file = browser_run(path, sizeof(path));
			if (MAIN_STOP() || dev_transition() || !picked_file) break;
			dev_local_game();
			if (start_game(path, NULL, NULL, false)) {
				at_home = false;
				break;
			}
			if (MAIN_STOP()) break;
			if (!dev_remote_game()) show_error(launch_error);
			if (MAIN_STOP()) break;
		}
		if (MAIN_STOP()) break;
		// Reopen the configured collection when the browser visit ends, including after play.
		if (!dev_transition())
			use_library = g_cfg.games_dir[0] && library_load(g_cfg.games_dir, false);
	}

    bottom_dim_resume_for(BD_EXIT);
    if(bb_update_committed()) {
        /* AM replaced this title. No scene leave, drawing, config, font, sound playback,
         * cert, or ROMFS reads are allowed here. All workers were drained first.
         * Every step is bounded and journaled (updates/phase.txt). At the first one that
         * does not finish in time no further step runs: its thread and everything it can
         * reach stay as they are, the relaunch turns into a return to HOME and
         * exit_terminal ends the process. */
        bool clean = bb_update_shutdown_timeout(BB_UPDATE_JOIN_NS);
        bb_update_record(BB_UP_INSTALLER_JOIN, clean);
        if (clean) {
            clean = covers_network_exit(BB_UPDATE_JOIN_NS);
            bb_update_record(BB_UP_COVERS_EXIT, clean);
        }
        if (clean) {
            clean = dev_shutdown_timeout(BB_UPDATE_JOIN_NS);
            bb_update_record(BB_UP_DEVNET_EXIT, clean);
        }
        if (clean) {
            /* The NDSP thread (or CSND) must be gone before main returns; a reader
             * still running keeps ROMFS mounted. */
            clean = uisound_stop_reads(BB_UPDATE_JOIN_NS) && exit_step(&exit_audio, BB_UPDATE_JOIN_NS);
            bb_update_record(BB_UP_AUDIO_EXIT, clean);
        }
        if (clean) {
            romfsExit();
            bb_update_record(BB_UP_ROMFS_EXIT, 1);
        }
        bool relaunch = bb_update_handoff(clean); /* consumed by aptExit */
        if (clean) {
            /* After the handoff's GPU check: the GSP event thread, like a normal quit's. */
            clean = exit_step(&exit_gpu, BB_UPDATE_JOIN_NS);
            bb_update_record(BB_UP_GPU_EXIT, clean);
            if (!clean && relaunch) {
                aptClearChainloader();
                bb_update_record(BB_UP_HOME_RETURN, 0);
            }
        }
        if (!clean)
            bb_platform_exit_terminal();
        return 0;
    }
    bb_games_dir_discover_cancel();
    log_begin_exit();bb_launch_note_closing();   /* a move into a game folder stops now, before the drain below waits for it */
    if (!bb_exit_abandoned() && !bb_update_shutdown_timeout(BB_UPDATE_JOIN_NS)) {
        bb_exit_abandon();
    }
	// Close in the HOME Menu leaves the GPU with it (video_exit) and skips
	// the restore hook that reopens the log.
	if (!gspHasGpuRight())
		log_resume();
	log_printf("exit: %s\n", aptShouldClose() ? "closed by the system" : "quit");
	// Remote UI captures may have enabled curl on the control server's SOC.
	// Close its connections before dev_shutdown releases that shared session.
    if (!bb_exit_abandoned()) {
        breadbox_import_shutdown();
        /* Importer and cover retirement drain first, while the index worker can still run it
         * (its retry may start the worker again); after the close no worker starts, so the
         * worker this shutdown waits for is the last one. */
        if(!covers_stop_wait_exit())bb_exit_abandon();
        if(!bb_exit_abandoned())bb_index_shutdown();
        if(!bb_exit_abandoned())bb_index_close();
        /* The shutdown waits 45 ms; a worker in a long job must still end before main returns. */
        for (u64 t0 = osGetTime(); !bb_exit_abandoned() && !bb_index_shutdown_done(); svcSleepThread(1000000LL))
            if (osGetTime() - t0 > 3000) {
                log_printf("exit: index worker did not stop\n");
                bb_exit_abandon();
                break;
            }
    }
    bb_platform_saves(BB_SAVES_EXIT);   /* waits for the last game's saves, then the player (or the close) decides */
    if (bb_exit_abandoned() || !video_gpu_accepting() || !video_gpu_retire()) {
        /* The index worker or a closed game's core still runs: what is left to do is
         * saving; everything else could free what that thread uses. A close
         * without GSP rights also leaves textures for process teardown. */
        if (!bb_platform_settings_exit()) log_printf(exit_settings_unwritten);   /* the app ends: the file is written (or retried) before it does, bounded */
        bb_platform_exit_terminal();
        return 0;
    }
	// each step is logged: a hang at exit shows up as the last line
	log_printf("exit: config\n");
	if (!bb_platform_settings_exit()) log_printf(exit_settings_unwritten);   /* the app ends: the file is written (or retried) before it does, bounded */
	if (bb_exit_abandoned()) {
		bb_platform_exit_terminal();
		return 0;
	}
	if (dev_enabled() && !exit_step(&exit_dev, BB_UPDATE_JOIN_NS)) {
		bb_platform_exit_terminal();
		return 0;
	}
	log_printf("exit: sound\n");
	if (!uisound_stop_reads(BB_UPDATE_JOIN_NS) || !exit_step(&exit_audio, BB_UPDATE_JOIN_NS)) {
		bb_platform_exit_terminal();
		return 0;
	}
	log_printf("exit: covers\n");
	if (!sw_nocovers && !covers_exit()) {
		bb_platform_exit_terminal();   // a cover worker still runs; covers_exit freed nothing
		return 0;
	}
	if (!video_gpu_accepting()) {
		bb_platform_exit_terminal();
		return 0;
	}
	if (gspHasGpuRight()) {
		video_gpu_idle();   // the submitted frame still reads the Room's textures and buffers
		log_printf("exit: Room GPU drained\n");
		exit_themes(); room_scene_exit();
		log_printf("exit: Room released\n");
	}
	log_printf("exit: ui\n");
	libui_exit();
	if (!exit_step(&exit_romfs, BB_UPDATE_JOIN_NS)) {
		bb_platform_exit_terminal();
		return 0;
	}
	bb_system_deinit();
	bb_whatsnew_exit(); ui_exit();
	log_printf("exit: video\n");
	if (!video_gpu_accepting()) {
		bb_platform_exit_terminal();
		return 0;
	}
	video_exit();
	if (!sw_noirrst)
		irrstExit();
	cfguExit();
	log_printf("exit: done\n");
	exit_log_retiring = true;
	if (!exit_step(&exit_log, BB_UPDATE_JOIN_NS))
		bb_platform_exit_terminal();
	return 0;
}

#include "components/main.inc"
