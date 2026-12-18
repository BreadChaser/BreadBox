/* Drive real QuickNES through the same generated entry wrappers as the device. */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "core_blob.h"
#include "gb_mem.h"
#include "retro_host.h"

const bb_system_t bb_system_nes = {0};
const bb_core_blob_header *bb_nes_blob;
extern const bb_retro_core bb_retro_nes;
void nes_linked_table(bb_core_blob_header *);

static unsigned pictures, samples;
static uint64_t now;
static bool held;

bool bb_exec_held(void) { return held; }
const bb_system_t *bb_session_system(void) { return held ? &bb_system_nes : NULL; }
static uint64_t ticks(void) { return now; }

static bool video(const void *pixels, unsigned width, unsigned height, size_t pitch, enum retro_pixel_format format)
{
 assert(pixels && width && height && pitch >= width * 2 && format == RETRO_PIXEL_FORMAT_RGB565);
 pictures++;
 return true;
}

static void audio(const int16_t *pcm, size_t frames)
{
 assert(pcm);
 samples += frames;
}

int main(int argc, char **argv)
{
 assert(argc == 2);
 FILE *file = fopen(argv[1], "rb");
 assert(file && fseek(file, 0, SEEK_END) == 0);
 long size = ftell(file);
 assert(size > 0 && fseek(file, 0, SEEK_SET) == 0);
 void *rom = malloc(size);
 assert(rom && fread(rom, 1, size, file) == (size_t)size && fclose(file) == 0);

 bb_core_blob_header image = {0};
 nes_linked_table(&image);
 held = true;
 bb_nes_blob = &image;
 static _Alignas(16) unsigned char arena[1024 * 1024];
 bb_gb_mem_open(arena, sizeof(arena));
 bb_retro_host host;
 bb_retro_desc desc = {.system = &bb_system_nes, .core = &bb_retro_nes, .max_width = 256, .max_height = 240};
 bb_retro_services services = {.ticks = ticks, .ticks_per_second = 1000000, .video = video, .audio = audio};
 struct retro_game_info game = {.path = argv[1], .data = rom, .size = size};
 assert(bb_retro_open(&host, &desc, &services, &game));
 for(unsigned i = 0; i < 120; i++) {
  now = host.clock.next;
  assert(bb_retro_step(&host, 0));
  bb_retro_pace(&host);
 }
 assert(pictures == 120 && samples > 0);
 size_t bytes = bb_retro_nes.serialize_size(), written;
 void *state = malloc(bytes), *reloaded = malloc(bytes);
 assert(bytes && state && reloaded && bb_retro_state_save(&host, state, bytes, &written) && written == bytes);
 now = host.clock.next;
 assert(bb_retro_step(&host, 0));
 assert(bb_retro_state_load(&host, state, bytes, false) == BB_STATE_OK);
 assert(bb_retro_state_save(&host, reloaded, bytes, &written) && written == bytes);
 assert(memcmp(state, reloaded, bytes) == 0);
 free(reloaded);
 free(state);
 bb_retro_close(&host);
 bb_nes_blob = NULL;
 held = false;
 bb_gb_mem_stats stats;
 bb_gb_mem_close(&stats);
 assert(!stats.failed && stats.requests > 0 && stats.peak > 0 && stats.blocks_left == 0);
 free(rom);
 puts("QuickNES generated loadable entries: video, audio, postcard and allocator teardown PASS");
}
