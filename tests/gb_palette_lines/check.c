/* Prints one picture hash per frame for a ROM; run.sh compares two core builds. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "libretro.h"

static uint64_t hash;
static bool env(unsigned cmd, void *data)
{
 if(cmd == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
 if(cmd == RETRO_ENVIRONMENT_GET_CAN_DUPE){*(bool *)data = true;return true;}
 return false;
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
 hash = UINT64_C(14695981039346656037);
 for(unsigned y = 0; data && y < h; ++y)
  for(unsigned x = 0; x < w; ++x)
   hash = (hash ^ ((const uint16_t *)((const char *)data + y * pitch))[x]) * UINT64_C(1099511628211);
}
static size_t audio(const int16_t *d, size_t n){(void)d;return n;}
static void poll(void){}
static int16_t input(unsigned a, unsigned b, unsigned c, unsigned d){(void)a;(void)b;(void)c;(void)d;return 0;}

int main(int argc, char **argv)
{
 if(argc != 3)return 2;
 FILE *f = fopen(argv[1], "rb");
 static unsigned char rom[0x8000];
 if(!f || fread(rom, 1, sizeof rom, f) != sizeof rom)return 3;
 fclose(f);
 retro_set_environment(env);retro_set_video_refresh(video);retro_set_audio_sample_batch(audio);
 retro_set_input_poll(poll);retro_set_input_state(input);
 retro_init();
 struct retro_game_info game = {.path = argv[1], .data = rom, .size = sizeof rom};
 if(!retro_load_game(&game)){fprintf(stderr, "load failed\n");return 4;}
 for(int i = 0; i < atoi(argv[2]); ++i){retro_run();printf("%016llx\n", (unsigned long long)hash);}
 retro_unload_game();retro_deinit();
 return 0;
}
