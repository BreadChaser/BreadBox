/* The Nintendo DS image's entry points (core.mk, include/breadbox/core_blob.h). GPL-2.0-or-later.
 * The image has no libretro behaviour: the app drives the engine through the function table (nds_core_api.h).
 * The 21 entries exist because every loadable image has them; each one is safe to call and does nothing but
 * retro_get_memory_data / retro_get_memory_size, which hand out the table. */
#include <stdbool.h>
#include <stddef.h>
#include "libretro.h"
#include "nds_core_api.h"

/* Only the names matter here: the types are the headers' business on both sides of the table. */
#define NDS_API(name) extern char name[];
#include "nds_api.def"
#undef NDS_API

static const void *const api_table[BB_NDS_API_COUNT] = {
#define NDS_API(name) (const void *)name,
#include "nds_api.def"
#undef NDS_API
};

void retro_set_environment(retro_environment_t cb) { (void)cb; }
void retro_set_video_refresh(retro_video_refresh_t cb) { (void)cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { (void)cb; }
void retro_set_input_poll(retro_input_poll_t cb) { (void)cb; }
void retro_set_input_state(retro_input_state_t cb) { (void)cb; }
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned i, bool enabled, const char *code) { (void)i; (void)enabled; (void)code; }
void retro_init(void) {}
void retro_deinit(void) {}
void retro_run(void) {}
void retro_reset(void) {}
void retro_unload_game(void) {}
bool retro_load_game(const struct retro_game_info *g) { (void)g; return false; }
void retro_get_system_info(struct retro_system_info *p) { (void)p; }
void retro_get_system_av_info(struct retro_system_av_info *p) { (void)p; }
void *retro_get_memory_data(unsigned id) { return id == BB_NDS_API_ID ? (void *)api_table : NULL; }
size_t retro_get_memory_size(unsigned id) { return id == BB_NDS_API_ID ? sizeof(api_table) : 0u; }
size_t retro_serialize_size(void) { return 0u; }
bool retro_serialize(void *p, size_t n) { (void)p; (void)n; return false; }
bool retro_unserialize(const void *p, size_t n) { (void)p; (void)n; return false; }
