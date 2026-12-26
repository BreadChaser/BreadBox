/* Use the production registry and SNES probe without loading a device image. GPL-2.0-or-later. */
#include <assert.h>
#include <string.h>

#include "bb_registry.h"
#include "bb_profile.h"
#include "bb_pause.h"
#include "retro_ctr.h"
#include "snes_blob.h"

extern const bb_system_t bb_system_snes;
const bb_system_t *const bb_systems[] = {&bb_system_snes};
const unsigned bb_system_count = 1;
unsigned char ndrc_bss[4096 * 1024];
const bb_retro_core bb_retro_snes = {0};
const bb_save_ops bb_retro_ctr_save_ops = {0};
const bb_cheat_ops bb_snes_cheat_pause = {0};
static const bb_profile *opened_profile;
unsigned bb_platform_model(void) { return BB_NEW; }
bool bb_retro_ctr_state(int slot, bool save) { (void)slot; (void)save; return false; }
bool bb_retro_ctr_key(const char *key, unsigned frames) { (void)key; (void)frames; return false; }
void bb_retro_ctr_speed(const bb_retro_speed *speed) { (void)speed; }
bool bb_snes_emulator_test(void) { return false; }
bool bb_snes_blob_load(char *error, size_t cap) { (void)error; (void)cap; return false; }
void bb_snes_blob_unload(void) {}
void bb_save_invalidate(void) {}
const char *bb_pause_hotkey(int index) { (void)index; return ""; }
void bb_pause_notice(const char *message) { (void)message; }
int bb_retro_ctr_rewind_state(void) { return 0; }
bool bb_retro_ctr_finish_failed_rewind(void) { return false; }
void bb_speed_ff_next(void) {}
int bb_speed_back(void) { return 0; }
void bb_profile_open(bb_profile *p, const char *system, const char *section, const char *key,
                     const bb_setting_desc *schema, unsigned count, unsigned model)
{
    assert(!strcmp(system, "snes") && !strcmp(section, "settings") && model == BB_NEW);
    assert(!opened_profile || p == opened_profile);
    opened_profile = p;
    p->count = count;
    if (key)
        assert(!strcmp(key, "SNES-test"));
    p->value[0] = key ? 0 : schema[0].def[BB_NEW];
}
bool bb_profile_change(bb_profile *p, unsigned i, int direction) { (void)p; (void)i; (void)direction; return false; }
bool bb_profile_clear(bb_profile *p, unsigned i) { (void)p; (void)i; return false; }
bool bb_profile_set(bb_profile *p, unsigned i, int value) { (void)p; (void)i; (void)value; return false; }
const char *bb_profile_source(const bb_profile *p, unsigned i) { (void)p; (void)i; return ""; }

bb_run_result bb_retro_ctr_run(const bb_launch *launch, const bb_retro_desc *desc, char *error, size_t cap)
{
    (void)launch;
    (void)desc;
    (void)error;
    (void)cap;
    return BB_RUN_FAILED;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    bb_entry entry = {0};
    assert(bb_system_probe_path(argv[1], &entry) == &bb_system_snes);
    assert(!strcmp(entry.title, "tone"));
    assert(!bb_system_probe_path(argv[2], NULL));
    assert(bb_system_snes.cheats && bb_system_snes.npause_rows == 2);
    assert(bb_system_snes.models == BB_MODEL_ALL);
    assert(bb_system_snes.budget[BB_OLD].heap_kib && bb_system_snes.budget[BB_OLD].linear_kib);
    assert(bb_system_snes.budget[BB_OLD].exec_kib);
    assert(bb_system_snes.budget[BB_NEW].heap_kib && bb_system_snes.budget[BB_NEW].linear_kib);
    assert(bb_system_snes.budget[BB_NEW].exec_kib && bb_system_snes.nsettings == 1);
    const bb_setting_desc *rewind = bb_system_snes.settings;
    assert(rewind->models == BB_MODEL_ALL && rewind->kind == BB_SET_TOGGLE);
    assert(rewind->def[BB_OLD] == 1 && rewind->def[BB_NEW] == 1);
    assert(bb_system_snes.setting_value(0) == 1);
    bb_system_snes.settings_open("snes:SNES-test");
    assert(bb_system_snes.setting_value(0) == 0);
    bb_system_snes.settings_open(NULL);
    assert(bb_system_snes.setting_value(0) == 1);
    char error[128];
    bb_content_id id = {0};
    assert(bb_system_snes.identify(argv[1], &entry, &id, error, sizeof(error)));
    assert(!strncmp(id.key, "SNES-", 5) && id.crc);
    assert(!bb_system_snes.identify(argv[2], &entry, &id, error, sizeof(error)));
    return 0;
}
