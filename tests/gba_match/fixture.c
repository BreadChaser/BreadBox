/* Deterministic libretro source for recorder protocol tests. */
#include <libretro.h>
#include <stdint.h>
#include <string.h>
static retro_environment_t env;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio;
static retro_input_state_t input;
static unsigned frame;
static void (*io_cb)(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
void retro_test_set_io_trace(void (*cb)(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned)) { io_cb=cb; }
static uint16_t pixels[240*160];
static uint8_t save[16];
void retro_test_get_audio_clips(unsigned long long *positive,unsigned long long *negative,unsigned long long *total) {
    *positive=frame;*negative=0;*total=frame*1024;
}
void retro_set_environment(retro_environment_t cb) { env=cb; }
void retro_set_video_refresh(retro_video_refresh_t cb) { video=cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio=cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
void retro_set_input_state(retro_input_state_t cb) { input=cb; }
void retro_set_input_poll(retro_input_poll_t cb) { (void)cb; }
void retro_init(void) {
    enum retro_pixel_format format=RETRO_PIXEL_FORMAT_RGB565;
    env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT,&format);
}
void retro_get_system_info(struct retro_system_info *info) {
    *info=(struct retro_system_info){.library_name="fixture",.library_version="1"};
}
bool retro_load_game(const struct retro_game_info *game) { return game->size>=192; }
void retro_get_system_av_info(struct retro_system_av_info *av) {
    memset(av,0,sizeof(*av));av->timing.fps=60;av->timing.sample_rate=32768;
}
void retro_run(void) {
    unsigned mask=(uint16_t)input(0,RETRO_DEVICE_JOYPAD,0,RETRO_DEVICE_ID_JOYPAD_MASK);
    save[frame%16]=mask&255;
    if(io_cb) io_cb(0,0x128,0x2000,0x08000100,12,160);
    for(unsigned i=0;i<240*160;i++) pixels[i]=(uint16_t)(frame+mask);
    video(pixels,240,160,240*2);
    int16_t samples[1024];
    for(unsigned i=0;i<1024;i++) samples[i]=(int16_t)((i+frame)%100);
    samples[0]=32767;samples[1]=-32768;audio(samples,512);frame++;
}
size_t retro_get_memory_size(unsigned id) { return id==RETRO_MEMORY_SAVE_RAM?sizeof(save):0; }
void *retro_get_memory_data(unsigned id) { return id==RETRO_MEMORY_SAVE_RAM?save:0; }
void retro_unload_game(void) {}
void retro_deinit(void) {}
