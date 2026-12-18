/* The Game Boy Palette reaches the core: at launch (system default or a game's own value) and, while the game
 * runs, when the pause menu closes - the core is told its options changed and reads the new look on the next
 * frame. A Game Boy Color cartridge never changes it. Runs the real shared host and gb_retro.c against a fake core
 * that reads its options the way Gambatte does (GET_VARIABLE_UPDATE, then GET_VARIABLE). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "gb_retro.h"
#include <stdlib.h>
#include <sys/stat.h>

static retro_environment_t env;
static char colorization[32], palette[32];
static unsigned updates, reads;

static void set_env(retro_environment_t cb) { env = cb; }
static void nothing(void) {}
static bool activate(void) { return true; }
static void set_video(retro_video_refresh_t cb) { (void)cb; }
static void set_batch(retro_audio_sample_batch_t cb) { (void)cb; }
static void set_input(retro_input_state_t cb) { (void)cb; }
static void set_sample(retro_audio_sample_t cb) { (void)cb; }
static void set_poll(retro_input_poll_t cb) { (void)cb; }
static void read_options(void)
{
 struct retro_variable v = {"gambatte_gb_colorization", NULL};
 colorization[0] = palette[0] = 0;
 if(env(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value)
  snprintf(colorization, sizeof(colorization), "%s", v.value);
 v = (struct retro_variable){"gambatte_gb_internal_palette", NULL};
 if(env(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value)
  snprintf(palette, sizeof(palette), "%s", v.value);
 reads++;
}
static bool load(const struct retro_game_info *g)
{
 (void)g;
 struct retro_system_av_info a = {.timing = {60, 32768}};
 assert(env(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &a));
 read_options();
 return true;
}
static void run(void)   /* retro_run's tail */
{
 bool updated = false;
 if(env(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
  updates++;
  read_options();
 }
}
static void av(struct retro_system_av_info *a) { *a = (struct retro_system_av_info){.timing = {60, 32768}}; }
static void *memory(unsigned id) { (void)id; return NULL; }
static size_t zero(unsigned id) { (void)id; return 0; }
static size_t state_size(void) { return 0; }
static bool serialize(void *p, size_t n) { (void)p; (void)n; return true; }
static bool unserialize(const void *p, size_t n) { (void)p; (void)n; return true; }
static uint64_t ticks(void) { return 0; }
static void sleep_ticks(uint64_t n) { (void)n; }
static bool picture(const void *p, unsigned w, unsigned h, size_t pitch, enum retro_pixel_format f) { (void)p; (void)w; (void)h; (void)pitch; (void)f; return true; }
static void sound(const int16_t *p, size_t n) { (void)p; (void)n; }
static void logging(const char *s) { (void)s; }
static const bb_retro_core core = {.activate = activate, .deactivate = nothing, .set_environment = set_env, .set_video_refresh = set_video,
 .set_audio_sample = set_sample, .set_audio_sample_batch = set_batch, .set_input_poll = set_poll, .set_input_state = set_input,
 .init = nothing, .deinit = nothing, .run = run, .reset = nothing, .unload_game = nothing, .load_game = load,
 .get_system_av_info = av, .get_memory_data = memory, .get_memory_size = zero, .serialize_size = state_size,
 .serialize = serialize, .unserialize = unserialize};

static bb_retro_host host;
static bb_retro_desc desc;
static struct retro_game_info game;   /* the cartridge file the core is given (it streams from the file) */

static void start(unsigned palette_value, bool color)
{
 memset(&desc, 0, sizeof(desc));
 bb_gb_retro_config(&desc, &core);
 bb_gb_retro_palette(&desc, color ? 0 : palette_value);   /* what sys_gb.c does at launch */
 bb_retro_services services = {ticks, 1000000, sleep_ticks, picture, sound, logging};
 reads = updates = 0;
 assert(bb_retro_open(&host, &desc, &services, &game));
}
static void frame(void) { core.run(); }

int main(void)
{
 static char rom[300];
 snprintf(rom, sizeof(rom), "%s/gb-palette-test.gb", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
 FILE *file = fopen(rom, "wb");
 assert(file);
 static unsigned char blank[32768];
 assert(fwrite(blank, 1, sizeof(blank), file) == sizeof(blank));
 fclose(file);
 game = (struct retro_game_info){.path = rom, .size = sizeof(blank)};
 /* Launch: every setting value reaches the core (a system default and a game's own value are both just value[3]). */
 static const char *const looks[3][2] = {{"custom", ""}, {"internal", "GB - DMG"}, {"internal", "GB - Pocket"}};
 for(unsigned p = 0; p < 3; p++) {
  start(p, false);
  assert(reads == 1 && !strcmp(colorization, looks[p][0]) && !strcmp(palette, looks[p][1]));
  bb_retro_close(&host);
 }

 /* A change made in the pause menu: nothing happens until the runner tells the core, then once. */
 start(0, false);
 bb_gb_retro_apply(false, 2);
 frame();
 assert(updates == 0 && !strcmp(colorization, "custom"));   /* not told yet */
 host.dirty = true;   /* retro_ctr.c, when the pause menu returns */
 frame();
 assert(updates == 1 && !strcmp(colorization, "internal") && !strcmp(palette, "GB - Pocket"));
 frame();
 assert(updates == 1);   /* once */

 /* ... also back to gray, which has to name its look: a missing key would leave Pocket on screen. */
 bb_gb_retro_apply(false, 0);
 host.dirty = true;
 frame();
 assert(updates == 2 && !strcmp(colorization, "custom") && palette[0] == 0);
 bb_gb_retro_apply(false, 1);
 host.dirty = true;
 frame();
 assert(!strcmp(colorization, "internal") && !strcmp(palette, "GB - DMG"));
 bb_retro_close(&host);

 /* A Game Boy Color cartridge: the setting is not applied at launch nor changed later, whatever it says. */
 start(2, true);
 assert(!strcmp(colorization, "custom") && palette[0] == 0);
 bb_gb_retro_apply(true, 2);
 host.dirty = true;
 frame();
 assert(!strcmp(colorization, "custom") && palette[0] == 0);
 bb_retro_close(&host);
 /* Gray is a palette file whose white is full white once the core turns it into its 565 pixel (its own table gives 255,251,255). */
 {
  char dir[256];
  snprintf(dir, sizeof(dir), "%s/gb-gray-test", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
  assert(bb_gb_retro_gray_file(dir) && bb_gb_retro_gray_file(dir));   /* written, then found as is */
  char path[300], text[1024] = {0};
  snprintf(path, sizeof(path), "%s/palettes/default.pal", dir);
  FILE *f = fopen(path, "rb");
  assert(f && fread(text, 1, sizeof(text) - 1, f) == strlen(bb_gb_retro_gray_text()) && !strcmp(text, bb_gb_retro_gray_text()));
  fclose(f);
  unsigned white = 0, count = 0;
  for(const char *line = strstr(text, "Background0="); line; line = NULL) white = (unsigned)strtoul(line + 12, NULL, 10);   /* the core reads decimal */
  for(const char *p = text; (p = strstr(p, "=")); p += 1) count++;
  const unsigned rgb565 = (white & 0x0000F8) >> 3 | (white & 0x00FC00) >> 5 | (white & 0xF80000) >> 8;   /* the core's custom-palette conversion */
  assert(count == 12 && white == 0xFFFFFF && rgb565 == 0xFFFF && !strstr(text, "0x"));
 }
 puts("gb_palette: launch values, live change on resume, gray named, Color cartridge untouched: ok");
 return 0;
}
