/* Experimental New Nintendo 3DS SNES adapter. GPL-2.0-or-later. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "ui_words.h"
#include "app_policy.h"
#include "bb_pause.h"
#include "bb_profile.h"
#include "bb_save.h"
#include "bb_system.h"
#include "cold_code.h"
#include "retro_ctr.h"
#include "retro_rewind_host.h"
#include "retro_speed.h"
#include "snes_blob.h"
#include "ui.h"
#ifdef BB_SNES_EMULATOR_TEST
#include "dev_switches.h"
#endif
#include "../../build/systems/snes/loadable.h"

BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;

extern const bb_retro_core bb_retro_snes;
extern const bb_system_t bb_system_snes;
extern const bb_cheat_ops bb_snes_cheat_pause;
extern unsigned char ndrc_bss[];

static const char *const extensions[] = {".sfc", ".smc", ".swc", ".fig", NULL};
static const char *const hints[] = {"snes", "sfc", "super nintendo", "super famicom", NULL};
static const bb_setting_desc settings[] = {
    {.key = "rewind", .label = "Rewind", .kind = BB_SET_TOGGLE, .category = BB_CAT_SAVES,
     .models = BB_MODEL_ALL, .def = {1, 1}},
    BB_PROFILE_DIM_ROW,
};
/* Keep the settings cache for the app's lifetime outside the fixed data gaps. */
static bb_profile *profile;
static char fault_message[256] BB_MENU_DATA;

static void settings_open(const char *key)
{
    if (!profile)
        profile = malloc(sizeof(*profile));
    if (!profile)
        return;
    if (key && !strncmp(key, "snes:", 5))
        key += 5;
    bb_profile_open(profile, "snes", "settings", key, settings, sizeof(settings)/sizeof(settings[0]), bb_platform_model());
}

static int setting_value(unsigned index)
{
    if (!profile)
        settings_open(NULL);
    return profile && index == 0 ? profile->value[0] : -1;
}

static void setting_change(unsigned index, int direction)
{
    if (profile)
        bb_profile_change(profile, index, direction);
}

static void setting_clear(unsigned index)
{
    if (profile)
        bb_profile_clear(profile, index);
}

static const char *setting_source(unsigned index) { return profile ? bb_profile_source(profile, index) : ""; }

static bool core_environment(unsigned command, void *data)
{
    if (command != RETRO_ENVIRONMENT_SET_MESSAGE || !data)
        return false;
    const struct retro_message *notice = data;
    snprintf(fault_message, sizeof(fault_message), "%s", notice->msg);
    bb_save_invalidate();
    return true;
}

static const bb_retro_ext core_ext = {.environment = core_environment};

#ifdef BB_SNES_EMULATOR_TEST
static bool test_switch(const char *option)
{
    if (bb_snes_emulator_test())
        for (unsigned i = 0; i < sizeof(sw_opt) / sizeof(sw_opt[0]) && sw_opt[i][0]; ++i)
            if (!strcmp(option, sw_opt[i]))
                return true;
    return false;
}
#endif

static bool valid_size(uint64_t length)
{
    uint64_t content = length - (length % 32768 == 512 ? 512 : 0);
    return content >= 32768 && content <= 8 * 1024 * 1024 && content % 32768 == 0;
}

static bb_probe_result probe(const bb_probe_input *in, bb_entry *out)
{
    if (!in->head_len || !valid_size(in->size))
        return BB_PROBE_NO;
    snprintf(out->title, sizeof(out->title), "%s", in->name);
    char *dot = strrchr(out->title, '.');
    if (dot)
        *dot = '\0';
    return BB_PROBE_YES;
}

static bool identify(const char *path, const bb_entry *entry, bb_content_id *id, char *error, size_t cap)
{
    (void)entry;
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    unsigned char buffer[4096];
    uLong crc = crc32(0, NULL, 0);
    uint64_t bytes = 0;
    for (size_t n; (n = fread(buffer, 1, sizeof(buffer), file));) {
        bytes += n;
        if (bytes > 8 * 1024 * 1024 + 512)
            break;
        crc = crc32(crc, buffer, (uInt)n);
    }
    bool ok = !ferror(file) && valid_size(bytes);
    fclose(file);
    if (!ok) {
        snprintf(error, cap, "Could not read the SNES cartridge.");
        return false;
    }
    snprintf(id->key, sizeof(id->key), "SNES-%08lx", (unsigned long)crc);
    id->crc = crc;
    return true;
}

static bb_run_result run(const bb_launch *launch, char *error, size_t cap)
{
    if (!bb_snes_blob_load(error, cap))
        return BB_RUN_FAILED;
    fault_message[0] = '\0';
    settings_open(launch->id.key);
    /* Worker timing is an emulator experiment until its lifecycle is verified. */
    const struct retro_variable options[] = {
#ifdef BB_SNES_EMULATOR_TEST
        {"supafaust_renderer", test_switch("snes_renderer=mt") ? "mt" : "st"},
        {"breadbox_snes_fault", test_switch("snes_fault=run") ? "run" : "off"},
#else
        {"supafaust_renderer", "st"},
#endif
        {"supafaust_thread_affinity_emu", "0x0"},
        {"supafaust_thread_affinity_ppu", "0x0"},
        {NULL, NULL}
    };
    const bb_retro_desc desc = {
        .system = &bb_system_snes, .core = &bb_retro_snes, .system_dir = APP_SD_ROOT "/bios",
        .ext = &core_ext,
        .variables = options, .max_width = 512, .max_height = 480, .screen_size = 1,
        .defer_skipped = true, .big_content_rules = true,
        .keys = {
            [RETRO_DEVICE_ID_JOYPAD_A] = KEY_A, [RETRO_DEVICE_ID_JOYPAD_B] = KEY_B,
            [RETRO_DEVICE_ID_JOYPAD_X] = KEY_X, [RETRO_DEVICE_ID_JOYPAD_Y] = KEY_Y,
            [RETRO_DEVICE_ID_JOYPAD_L] = KEY_L, [RETRO_DEVICE_ID_JOYPAD_R] = KEY_R,
            [RETRO_DEVICE_ID_JOYPAD_SELECT] = KEY_SELECT, [RETRO_DEVICE_ID_JOYPAD_START] = KEY_START,
            [RETRO_DEVICE_ID_JOYPAD_UP] = KEY_UP | KEY_CPAD_UP,
            [RETRO_DEVICE_ID_JOYPAD_DOWN] = KEY_DOWN | KEY_CPAD_DOWN,
            [RETRO_DEVICE_ID_JOYPAD_LEFT] = KEY_LEFT | KEY_CPAD_LEFT,
            [RETRO_DEVICE_ID_JOYPAD_RIGHT] = KEY_RIGHT | KEY_CPAD_RIGHT,
        },
    };
    const bool rewind = profile && profile->value[0];
    const size_t rewind_bytes = rewind ? (bb_platform_model() == BB_NEW ? 2 * 1024 * 1024 : 1 * 1024 * 1024) : 0;
    const bb_retro_speed speed = {.fast_forward = true, .rewind_bytes = rewind_bytes};
    bb_retro_ctr_speed(&speed);
    bb_run_result result = bb_retro_ctr_run(launch, &desc, error, cap);
    bb_retro_ctr_speed(NULL);
    bb_snes_blob_unload();
    if (fault_message[0]) {
        snprintf(error, cap, "%s", fault_message);
        return BB_RUN_FAILED;
    }
    return result;
}

static const char *ff_value(void) { return bb_pause_hotkey(0); }
static const char *rewind_value(void) { return bb_pause_hotkey(1); }
static bool ff_change(int direction) { (void)direction; bb_speed_ff_next(); return true; }

static bool rewind_change(int direction)
{
    (void)direction;
    int state = bb_retro_ctr_rewind_state();
    if (state != BB_RETRO_REWIND_ON) {
        bb_pause_notice(state == BB_RETRO_REWIND_MEMORY ? UI_REWIND_NO_MEMORY
                                                       : "Rewind is off for this game. Turn it on in Settings.");
        return false;
    }
    int steps = bb_speed_back();
    if (steps > 0)
        return true;
    if (steps == BB_SPEED_BACK_REFUSED)
        return false;   /* the card's own notice is up */
    if (steps == BB_SPEED_RESTART) {
        bb_pause_notice(bb_retro_ctr_finish_failed_rewind() ? UI_REWIND_RESTARTED
                                                          : UI_REWIND_RESTART_TO_CONTINUE);
        return true;
    }
    if (steps == 0) {
        bb_pause_notice("Nothing to rewind yet. Play a little first.");
        return false;
    }
    bb_pause_notice(UI_REWIND_GOES_ON);
    return true;   /* the game goes on, as the notice says: the card closes */
}

static const bb_pause_row pause_rows[] = {
    {.label = "Fast forward", .value = ff_value, .activate = ff_change, .icon = UI_ICON_FF, .tone = UI_TONE_BLUE},
    {.label = "Rewind", .value = rewind_value, .activate = rewind_change, .icon = UI_ICON_REWIND, .tone = UI_TONE_BLUE},
};

static const bb_dev_ops dev = {.state = bb_retro_ctr_state, .key = bb_retro_ctr_key};

static BB_MENU_CODE bool settings_profile(bb_profile *held,bool system)
{
 return bb_profile_select(profile,held,system);
}
static BB_MENU_CODE int dim_preference(int command){return bb_profile_dim(profile,command);}
const bb_system_t bb_system_snes = {
    .abi = BB_SYSTEM_ABI, .id = "snes", .name = "Super Nintendo", .short_name = "SNES",
    .release_year = 1991, .release_month = 8, .models = BB_MODEL_ALL,
    .link = BB_LINK_STATIC, .stereo = BB_STEREO_NONE,
    .extensions = extensions, .folder_hints = hints,
    .probe_bytes = 1, .probe = probe, .identify = identify, .run = run,
    .controls = true, .fast_forward = true, .rewind = true, .cheats = &bb_snes_cheat_pause,
    .settings_profile=settings_profile,.dim_preference=dim_preference,.settings = settings, .nsettings = sizeof(settings) / sizeof(settings[0])-1,
    .settings_open = settings_open, .setting_value = setting_value, .setting_change = setting_change,
    .setting_clear = setting_clear, .setting_source = setting_source,
    .pause_rows = pause_rows, .npause_rows = sizeof(pause_rows) / sizeof(pause_rows[0]),
    .dev = &dev, .save = &bb_retro_ctr_save_ops, .cover_db = "Nintendo - Super Nintendo Entertainment System",
    .arena_start = ndrc_bss, .arena_end = ndrc_bss + BB_SNES_LOADABLE_CLAIM_KIB * 1024u,
    .budget = {
        [BB_OLD] = {.heap_kib = 4 * 1024, .linear_kib = 9 * 1024, .exec_kib = BB_SNES_LOADABLE_CLAIM_KIB},
        [BB_NEW] = {.heap_kib = 6 * 1024, .linear_kib = 9 * 1024, .exec_kib = BB_SNES_LOADABLE_CLAIM_KIB},
    },
};
