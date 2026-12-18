/* 3DS devices for the shared libretro host. GPL-2.0-or-later.
 * Persistence and pause policy belong to the shell services. */
#include <string.h>
#include "ui_words.h"
#include "libretro.h"
#include "question_text.h"
#include "app_paths.h"
#include "bb_paths.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
bool bbp_route_declined(void) __attribute__((weak));   /* the owner-state module: Back on a save card */
#endif
#include "app_log.h"
#include "platform_video.h"
#include "video_close.h"
#include "dev_switches.h"
#include "audio.h"
#include "app_input.h"
#include "ui.h"
#include "r15_screens.h"
#include "play_panel.h"
#include "bottom_dim.h"
#include "statsview.h"
#include "app_config.h"
#include "playlog.h"
#include "home.h"
#include "app_main.h"
#include "retro_ctr.h"
#include "devtools.h"
#include "bb_save.h"
#include "bb_loading.h"
#include "fs_path.h"
#include "bb_pause.h"
#include "bb_feature_ui.h"
#include "ui_format.h"
#ifdef BB_RETRO_SPEED
#include "game_palette.h"
#include "retro_rewind.h"
#include "retro_rewind_host.h"
#include "retro_speed.h"
#endif
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <zlib.h>
#include "cold_code.h"
/* Game Boy builds (-DBB_CORE_MEMORY_RULES, build/3ds/Makefile) link this runner only for the Game Boy: all of it then goes
 * to the layout's gaps, its biggest zeroed state to the data gaps (the late zeroed room is about 3 KiB), so a Game Boy build
 * keeps the shipping layout (docs/dev/loadable-core.md). Other builds never link it. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#define CHEAT_SOURCE const bbp_game *game
#define CHEAT_OPEN(desc,path,key,valid) \
 bb_cheats_open_game(&cheats,game,(desc)->core->cheat_reset,(desc)->core->cheat_set,(path),(key),0,(valid))
#else
#define CHEAT_SOURCE const char *game
#define CHEAT_OPEN(desc,path,key,valid) \
 bb_cheats_open_with(&cheats,(desc)->system->id,game,(desc)->core->cheat_reset,(desc)->core->cheat_set,(path),(key),0,(valid))
#endif
#ifdef BB_CORE_MEMORY_RULES
BB_MENU_OBJECT;
#define RUNNER_STATE BB_MENU_DATA
#define RUNNER_SESSION BB_SESSION_BSS __attribute__((no_reorder))
#else
#define RUNNER_STATE
#define RUNNER_SESSION
#endif
static bb_retro_host host;
static C3D_Tex texture;
static Tex3DS_SubTexture sub;
static bool ready,sound,filter;
/* The session arena's original member order is part of the linked layout.
 * Keep it independent of the order in which the cold launcher uses it. */
static bb_cheats cheats RUNNER_SESSION;
static char state_base[PATH_LEN-24] RUNNER_SESSION;
#ifdef BB_RETRO_LAYERED_PICTURE
static const bb_retro_stereo_ops *stereo_ops RUNNER_SESSION;
#endif
#ifdef BB_RETRO_SPEED
static bool speed_muted RUNNER_SESSION;   /* fast forward and rewind frames make no sound */
#endif
static const char *cheat_db RUNNER_SESSION;
#ifdef BB_RETRO_SPEED
static int speed_icon RUNNER_SESSION;     /* 1 fast forward, -1 rewind, 0 normal */
static char speed_note[64] RUNNER_SESSION;
static uint64_t speed_note_until RUNNER_SESSION;
#endif
#ifdef BB_RETRO_LAYERED_PICTURE
static uint64_t upload_cost RUNNER_SESSION;
#endif
#ifdef BB_RETRO_SPEED
/* Buffered profiles have the two settings fields after the rewind timers. */
#ifndef BB_RETRO_CONTENT_BUFFER
static bb_retro_speed speed_cfg RUNNER_SESSION;
static int rewind_state RUNNER_SESSION;
#endif
static bool rewind_failed RUNNER_SESSION;
static bool loop_running RUNNER_SESSION; /* the Continue question owns the keys before the loop */
static bool rewind_hint RUNNER_SESSION;
static bool speed_on RUNNER_SESSION;
static unsigned speed_rewound RUNNER_SESSION, speed_extra RUNNER_SESSION;
static uint64_t speed_save_at RUNNER_SESSION;
#ifdef BB_RETRO_CONTENT_BUFFER
static bb_retro_speed speed_cfg RUNNER_SESSION;
static int rewind_state RUNNER_SESSION;
#endif
#endif
/* CRC-32 of the cartridge file for the bundled list, read in small pieces (a system whose core reads its own content has no copy here). */
BB_MENU_CODE static bool file_crc(const char *path,uint32_t *crc){
 FILE *f=fopen(path,"rb");if(!f)return false;
 unsigned char piece[2048];size_t got;uLong sum=crc32(0,NULL,0);
 while((got=fread(piece,1,sizeof(piece),f))>0)sum=crc32(sum,piece,(uInt)got);
 bool ok=!ferror(f);fclose(f);*crc=(uint32_t)sum;return ok;
}
void bb_retro_ctr_cheat_db(const char *path){cheat_db=path;}
static bool muted;
static int cheat_count(void){return (int)bb_cheats_count(&cheats);}
static const char *cheat_label(int i){return bb_cheats_label(&cheats,(unsigned)i);}
static const char *cheat_value(int i){return bb_cheats_enabled(&cheats,(unsigned)i)?"On":"Off";}
static void cheat_enter(void){bb_cheats_enter(&cheats);}
static void cheat_leave(void){bb_cheats_leave(&cheats);}
static void cheats_settle(void);
static const char *cheat_toggle(int i){const char *why=bb_cheats_toggle(&cheats,(unsigned)i)?NULL:bb_cheats_refusal(&cheats);cheats_settle();return why;}
static const char *cheat_note(int i){return bb_cheats_note(&cheats,(unsigned)i);}
static const char *cheat_add(void){return bb_cheats_keyboard(&cheats);}
BB_MENU_CONST const bb_cheat_ops bb_retro_ctr_cheats={cheat_count,cheat_label,cheat_value,cheat_toggle,cheat_add,cheat_note,cheat_enter,cheat_leave};
static unsigned screen_size=1;
static uint32_t injected;static unsigned injected_frames;
static char battery_path[PATH_LEN] RUNNER_STATE;
static uint64_t ticks(void){return svcGetSystemTick();}
static void sleep_ticks(uint64_t n){svcSleepThread(n*1000000000ULL/SYSCLOCK_ARM11);}
#ifdef BB_RETRO_SPEED
static void speed_say(const char *text);
static void audio(const int16_t *p,size_t n){if(sound && !muted && !speed_muted)audio_write(p,n);}
#else
static void audio(const int16_t *p,size_t n){if(sound && !muted)audio_write(p,n);}
#endif
/* The card's save errors (UI_NOT_SAVED): in the Pause card and in game for a few seconds, as GBA's save_notice does (the
 * Pause card may close at once, as it does after Pause -> Rewind, and then only the in-game line is left). */
static void save_notice(const char *text)
{
 bb_pause_notice(text);
#ifdef BB_RETRO_SPEED
 speed_say(text);
#endif
}
static void log_line(const char *s){log_printf("retro: %s",s);}
static unsigned power2(unsigned n){unsigned p=8;while(p<n && p<1024)p*=2;return p;}
static bb_retro_deferred deferred;
#ifdef BB_CORE_MEMORY_RULES
/* Game Boy builds (build/3ds/Makefile): a core that ends its session when its memory runs out says so here (gb_mem.h), and
 * a picture texture that cannot be made ends the session the same way: back to the library with the memory message, the
 * battery still written, no Continue point made from a session cut short. Such a system's core also reads its content
 * itself (big_content_rules: one copy in memory). Without the rules every macro below is a no-op. */
bool bb_core_memory_failed(void) __attribute__((weak));
static bool texture_failed;
#define MEMORY_LINE "Could not start the game\nCould not fit the cartridge in memory."
#define MEMORY_FAILED() (texture_failed || (bb_core_memory_failed && bb_core_memory_failed()))
#define MEMORY_BEGIN() (texture_failed=false)
#define TEXTURE_FAILED() (texture_failed=true)
#define READS_CONTENT(desc) (!(desc)->big_content_rules)
BB_MENU_CODE static bool memory_refused(bb_retro_host *h,void *rom,char *error,size_t cap)
{if(!MEMORY_FAILED())return false;bb_retro_close(h);free(rom);snprintf(error,cap,"%s",MEMORY_LINE);return true;}
BB_MENU_CODE static bool memory_end(char *error,size_t cap,bb_run_result *result)
{if(!MEMORY_FAILED())return false;snprintf(error,cap,"%s",MEMORY_LINE);*result=BB_RUN_FAILED;return true;}
/* A cheat the core's memory cannot hold is refused by the core and stays off here (saved), one at a time until the rest
 * fit; the game keeps running (gb_mem.h). Bit n = the n-th enabled cheat of the last apply. */
uint32_t bb_core_cheats_refused(void) __attribute__((weak));
bool bb_core_cheat_code_valid(const char *) __attribute__((weak));
#define CORE_CHEAT_VALID bb_core_cheat_code_valid
#else
#define CORE_CHEAT_VALID NULL
#endif

#if defined(BB_CORE_MEMORY_RULES) || (defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS)
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE static void open_core_cheats(const bb_retro_desc *desc,CHEAT_SOURCE,const void *rom,size_t size,const char *path)
#else
BB_MENU_CODE static void open_core_cheats(const bb_retro_desc *desc,CHEAT_SOURCE,const void *rom,size_t size,const char *path)
#endif
{
 uint32_t crc=0;
 const char *db=cheat_db;cheat_db=NULL;   /* one run's: the system sets it again at every launch */
 if(db && (rom?(crc=(uint32_t)crc32(0,rom,(uInt)size),true):file_crc(path,&crc))) {
  uint8_t key[4]={(uint8_t)(crc>>24),(uint8_t)(crc>>16),(uint8_t)(crc>>8),(uint8_t)crc};
  CHEAT_OPEN(desc,db,key,CORE_CHEAT_VALID);
 } else CHEAT_OPEN(desc,NULL,NULL,CORE_CHEAT_VALID);
}
#endif

#ifdef BB_CORE_MEMORY_RULES
#define CHEAT_REFUSED_LINE "Not enough memory for this cheat, so it stays off."
BB_MENU_CODE static void cheats_settle(void)
{
 bool any=false;
 for(uint32_t refused;bb_core_cheats_refused && (refused=bb_core_cheats_refused());){
  bool off=false;
  for(unsigned n=0;n<32 && !off;n++){
   int i=bb_cheats_nth_on(&cheats,n);
   if(i<0)break;
   if(!(refused&(1u<<n)))continue;
   if(!bb_cheats_toggle(&cheats,(unsigned)i))bb_cheats_force_off(&cheats,(unsigned)i);   /* off even if the file cannot be saved */
   off=any=true;
  }
  if(!off)break;
 }
 if(any)bb_pause_notice(CHEAT_REFUSED_LINE);
}
#else
#define MEMORY_FAILED() false
#define MEMORY_BEGIN() ((void)0)
#define TEXTURE_FAILED() ((void)0)
#define READS_CONTENT(desc) true
#define memory_refused(h,rom,error,cap) false
#define memory_end(error,cap,result) false
static void cheats_settle(void){}
#endif

#if !defined(BB_CORE_MEMORY_RULES) && (!defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS)
#define open_core_cheats(desc,key,rom,size,path) do{uint32_t crc_=0;const void *r_=(rom);const char *db_=cheat_db;cheat_db=NULL;\
 if(db_ && (r_?(crc_=(uint32_t)crc32(0,r_,(uInt)(size)),true):file_crc(path,&crc_))){uint8_t k4_[4]={(uint8_t)(crc_>>24),(uint8_t)(crc_>>16),(uint8_t)(crc_>>8),(uint8_t)crc_};\
  bb_cheats_open(&cheats,(desc)->system->id,key,(desc)->core->cheat_reset,(desc)->core->cheat_set,db_,k4_,0);}\
 else bb_cheats_open(&cheats,(desc)->system->id,key,(desc)->core->cheat_reset,(desc)->core->cheat_set,NULL,NULL,0);}while(0)
#endif
#ifdef BB_RETRO_LAYERED_PICTURE
void bb_retro_ctr_stereo(const bb_retro_stereo_ops *ops){stereo_ops=ops;}
bool bb_retro_ctr_frame_skipped(void){return host.skip;}

static void stereo_show(bool enabled)
{
 ui_wants_3d = enabled;
 bb_session_set_stereo(enabled);
}
/* The pause card and quick-save screens show the flat picture, in every build that has layered pictures. */
#define stereo_menu_enter() stereo_show(false)
#else
#define stereo_menu_enter() ((void)0)
#endif

/* Close can arrive between the two eye uploads or while recording a frame. The
 * render queue also checks at dispatch, where the recorded batch becomes GPU work. */
static void close_frame(void)
{
 if(video_gpu_accepting())video_hold();
 else video_gpu_discard_frame();
}
static bool upload_now(const void *data,unsigned w,unsigned h,size_t pitch,enum retro_pixel_format fmt)
{
 if(!video_gpu_accepting() || w>1024 || h>1024)return false;
 if(!video_gpu_wait_readers()){bb_exit_abandon();return false;}
 if(!video_gpu_accepting())return false;
 unsigned tw=power2(w),th=power2(h);
 if(ready && (texture.width!=tw || texture.height!=th)){
  close_frame();
  if(!video_gpu_retire() || !video_gpu_accepting())return false;
  video_texture_unbind();C3D_TexDelete(&texture);ready=false;
 }
 if(!ready){
  if(!C3D_TexInit(&texture,tw,th,GPU_RGB565)){TEXTURE_FAILED();return false;}
  ready=true;memset(texture.data,0,texture.size);
  C3D_TexSetWrap(&texture,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
  C3D_TexSetFilter(&texture,filter?GPU_LINEAR:GPU_NEAREST,filter?GPU_LINEAR:GPU_NEAREST);
 }
 if(!bb_retro_upload(texture.data,tw,th,data,w,h,pitch,fmt)){close_frame();return false;}
 sub=(Tex3DS_SubTexture){w,h,0,1,(float)w/tw,1-(float)h/th};
 if(!video_gpu_accepting())return false;
 GSPGPU_FlushDataCache(texture.data,texture.size);
 if(!video_gpu_accepting())return false;
 video_gpu_frame_begin();C2D_Prepare();return true;
}
/* A skipped picture is only remembered (no conversion, no GPU wait); a later shown picture replaces it, and
 * anything that needs the newest picture (pause card, postcard, Continue snapshot) uploads it first. */
static bool upload(const void *data,unsigned w,unsigned h,size_t pitch,enum retro_pixel_format fmt)
{
#ifdef BB_RETRO_LAYERED_PICTURE
 uint64_t begin=stereo_ops && !host.skip?ticks():0;
#endif
 bool uploaded = bb_retro_present(&deferred,host.desc->defer_skipped,host.skip,upload_now,data,w,h,pitch,fmt);
#ifdef BB_RETRO_LAYERED_PICTURE
 if(begin)upload_cost+=ticks()-begin;
 if(stereo_ops && !host.skip)
  stereo_show(uploaded && video_gpu_accepting() && stereo_ops->upload(w,h,texture.width,texture.height,filter) &&
              video_gpu_accepting());
#endif
 return uploaded;
}
static void flush_picture(void){bb_retro_flush(&deferred,upload_now);close_frame();}
static void release_texture(void)
{
 close_frame();
 if(video_gpu_retire()){
  if(ready){
   if(video_gpu_accepting())video_texture_unbind();
   C3D_TexDelete(&texture);
  }
 }else bb_exit_abandon();
#ifdef BB_RETRO_LAYERED_PICTURE
 if(stereo_ops){stereo_show(false);stereo_ops->release();}
#endif
 ready=false;deferred.valid=false;
}
static void draw(void *unused)
{
 (void)unused;if(!ready)return;
 float sx,sy;bb_retro_scale_aspect(sub.width,sub.height,host.av.geometry.aspect_ratio,screen_size,&sx,&sy);
 C3D_Tex *eye = &texture;
#ifdef BB_RETRO_LAYERED_PICTURE
 if(stereo_ops && ui_eye != 0 && ui_wants_3d){
  C3D_Tex *shifted = stereo_ops->texture(ui_eye > 0);
  if(shifted)eye=shifted;
 }
#endif
 C2D_Image image={eye,&sub};
 C2D_DrawImageAt(image,(400-sub.width*sx)/2,(240-sub.height*sy)/2,.5f,NULL,sx,sy);
#ifdef BB_RETRO_SPEED
 ui_speed_badge(speed_icon);
 if(speed_note[0] && ticks()<speed_note_until)ui_game_notice(speed_note,false);
#endif
}
/* Save postcards are written from linear memory, never the game's heap. */
static void *picture_memory;
/* The last picture for save postcards: the CPU copy of the tiled texture. */
typedef struct {uint16_t *px;unsigned *w,*h;} picture_args;
static bool read_texture(void *context)
{
 picture_args *a=context;uint16_t *px=a->px;unsigned *w=a->w,*h=a->h;
 if(!ready || sub.width>BB_THUMB_MAX_W || sub.height>BB_THUMB_MAX_H)return false;
 const uint16_t *in=texture.data;unsigned tw=texture.width;
 for(unsigned y=0;y<sub.height;y++)for(unsigned x=0;x<sub.width;x++)
  px[y*sub.width+x]=in[((((y>>3)*(tw>>3)+(x>>3))<<6)|(x&1)|((y&1)<<1)|((x&2)<<1)|((y&2)<<2)|((x&4)<<2)|((y&4)<<3))];
 *w=sub.width;*h=sub.height;return true;
}
static bool picture(uint16_t *px,unsigned *w,unsigned *h)
{
 /* The newest picture or none: a skipped frame that could not be uploaded is never replaced by an older one. */
 picture_args args={px,w,h};
 bool ok=bb_retro_snapshot(&deferred,upload_now,read_texture,&args);
 close_frame();
 return ok;
}
#ifdef BB_STATE_PREFLIGHT
BB_MENU_CODE const char *bb_state_session_refusal(const bb_system_t *system,const void *buf,size_t n,
                                                   const char **brief)
{
 if(!host.loaded || host.desc->system != system)
  return NULL;
 return bb_retro_state_refusal(&host,buf,n,brief);
}
BB_MENU_CODE static const char *state_launch_refusal(bool *back)
{
 const char *why=bb_save_stopped()?bb_save_refusal():NULL;
 if(why)*back=true;
 return why;
}
#else
#define state_launch_refusal(back) NULL
#endif
static size_t state_size(void){return host.loaded?host.desc->core->serialize_size():0;}
static BB_MENU_CODE size_t legacy_state_size(void){return bb_retro_legacy_state_size(&host);}
static bool state_save(void *p,size_t n,size_t *len){return bb_retro_state_save(&host,p,n,len);}
static bb_state_result state_load(const void *p,size_t n,bool keep){return bb_retro_state_load(&host,p,n,keep);}
static bool battery(void **p,size_t *n){return bb_retro_battery(&host,p,n);}
static size_t rtc_size(void){return bb_retro_rtc_size(&host);}
static bool rtc_get(void *p,size_t n){return bb_retro_rtc_get(&host,p,n);}
static bool rtc_set(const void *p,size_t n){return bb_retro_rtc_set(&host,p,n);}
const bb_save_ops bb_retro_ctr_save_ops={.state_size=state_size,.state_save=state_save,.state_load=state_load,
 .battery=battery,.rtc_size=rtc_size,.rtc_get=rtc_get,.rtc_set=rtc_set,.legacy_state_size=legacy_state_size,.protect_continue=true};
#ifdef BB_RETRO_SPEED
/* ---- Fast forward and rewind (BB_RETRO_SPEED; retro_speed.c has the key rules, retro_rewind.c the history) ----
 * The run loop calls the speed_* helpers below; outside Game Boy builds they are no-op macros. */
static void speed_say(const char *text)
{
 snprintf(speed_note,sizeof(speed_note),"%s",text);speed_note_until=ticks()+3*SYSCLOCK_ARM11;
}
void bb_retro_ctr_speed(const bb_retro_speed *s){speed_cfg=s?*s:(bb_retro_speed){0};}
int bb_retro_ctr_rewind_state(void){return rewind_state;}
bool bb_retro_ctr_finish_failed_rewind(void)
{
 deferred.valid=false;
 if(!host.invalid) {
  bb_speed_reset();
  return true;
 }
 rewind_failed=true;
 bb_save_invalidate();   /* a damaged core must never write battery or Continue */
 return false;
}
static void speed_begin(bool back)
{
 theme_game_begin();   /* the badge and notices use the game palette (GBA and PS1 set it at their start too) */
 rewind_failed=false;
 loop_running=true;bb_speed_begin(input_keys_held(),!g_new3ds);speed_icon=0;speed_muted=false;speed_note[0]=0;speed_on=rewind_hint=false;speed_extra=speed_rewound=0;speed_save_at=0;
 if(back)return;
 if(speed_cfg.rewind_bytes){
  size_t available=bb_mem_heap_largest();
  rewind_state=bb_retro_rewind_open(&host,speed_cfg.rewind_bytes,g_new3ds?2:BB_REWIND_INLINE);
  log_printf("retro: rewind largest heap before=%zu after=%zu\n",available,bb_mem_heap_largest());
 }
 if(rewind_state==BB_RETRO_REWIND_MEMORY)speed_say(UI_REWIND_NO_MEMORY);
}
static void speed_end(void)
{
 loop_running=false;bb_retro_rewind_close();rewind_state=BB_RETRO_REWIND_OFF;speed_muted=false;speed_icon=0;   /* gives the history's memory back before the saves need theirs */
}
static void speed_menu_enter(void)
{
 speed_icon=0;speed_muted=false;   /* the paused picture carries no badge */
}
static void speed_menu_leave(void){bb_speed_pause(input_keys_held());}
static bool speed_fast(void){return speed_on;}
/* The buttons the game gets this frame; fast forward runs its extra frames here, rewind steps back */
static uint32_t speed_pre(uint32_t held)
{
 speed_on=false;
 if(!speed_cfg.fast_forward)return held;
 held=bb_speed_input(held,input_hotkey_mask(0),input_hotkey_mask(1));
 speed_on=bb_speed_ff();speed_icon=speed_on?1:0;
 if(bb_speed_rewinding()){
  bool restart;int r=bb_speed_rewind_frame(&restart);
  if(r==BB_SPEED_REWIND_OFF){
   if(!rewind_hint)speed_say(rewind_state==BB_RETRO_REWIND_MEMORY?UI_REWIND_NO_MEMORY:"Enable Rewind in Settings first");
   rewind_hint=true;
  } else {
   speed_icon=-1;
   if(r==BB_SPEED_REWIND_END)speed_say("Rewound as far as it goes");
   else if(r==BB_SPEED_REWIND_FAILED && restart){
    if(bb_retro_ctr_finish_failed_rewind())speed_say(UI_REWIND_RESTARTED);
    else speed_say(UI_REWIND_RESTART_TO_CONTINUE);
   }
   else if(r==BB_SPEED_REWIND_FAILED)speed_say(UI_REWIND_GOES_ON);
  }
 } else rewind_hint=false;
 speed_muted=speed_on || speed_icon<0;
 if(speed_icon<0)speed_rewound++;
 /* Fast forward: up to 3 more frames per shown frame, no picture; the clock never owes frames afterwards. */
 for(unsigned extra=speed_on?BB_SPEED_FF_EXTRA:0;extra;extra--){bb_retro_run_frame(&host,held,true);bb_speed_capture();speed_extra++;}
 if(speed_on)bb_retro_rebase(&host);
 return held;
}
static void speed_post(void){if(speed_cfg.fast_forward && speed_icon>=0)bb_speed_capture();}   /* not while stepping back */
/* Fast forward steps the frame count by 4: the battery flush follows a due time, not a modulo. */
static bool speed_save_due(void)
{
 if(host.frames<speed_save_at)return false;
 speed_save_at=host.frames+180;return true;
}
static void speed_report(unsigned emulated)
{
 if(speed_extra || speed_rewound)log_printf("retro: speed fast_forward_extra_frames=%u rewind_frames=%u rewind_kib=%u emulated=%u\n",speed_extra,speed_rewound,bb_speed_history_kib(),emulated);
 speed_extra=speed_rewound=0;
}
#define SAVE_DUE() speed_save_due()
#else
#define speed_begin(back) ((void)0)
#define speed_end() ((void)0)
#define speed_menu_enter() ((void)0)
#define speed_menu_leave() ((void)0)
#define speed_fast() false
#define speed_pre(held) (held)
#define speed_post() ((void)0)
#define speed_report(emulated) ((void)0)
#define SAVE_DUE() (!(host.frames%180))
#endif
static void pause_audio(bool paused)
{
#ifdef BB_RETRO_LAYERED_PICTURE
 if(stereo_ops)stereo_ops->pause(paused);
#endif
 if(sound)audio_pause(paused);
 playlog_pause(paused);
}
static void rebase(void){bb_retro_rebase(&host);}
#ifdef BB_RETRO_SPEED
static void reset(void){host.desc->core->reset();bb_speed_reset();}
static void restored(void)
{if(sound){audio_exit();sound=audio_init(host.av.timing.sample_rate);audio_pause(true);}rebase();bb_speed_reset();}
#else
static void reset(void){host.desc->core->reset();}
static void restored(void)
{if(sound){audio_exit();sound=audio_init(host.av.timing.sample_rate);audio_pause(true);}rebase();}
#endif
bool bb_retro_ctr_state(int slot,bool save)
{
 if(!host.loaded || slot<0 || slot>BB_SLOT_LAST)return false;   /* a file index: devcontrol maps the remote's card number (bb_slots.h) */
 bool ok=bb_save_state(slot,save);
 if(!save && ok && sound && !bb_pause_active())audio_pause(false);
 return ok;
}
bool bb_retro_ctr_key(const char *name,unsigned frames)
{
 static const char *names[]={"a","b","start","select","up","down","left","right","l","r"};
 static const uint32_t keys[]={KEY_A,KEY_B,KEY_START,KEY_SELECT,KEY_UP,KEY_DOWN,KEY_LEFT,KEY_RIGHT,KEY_L,KEY_R};
 if(!host.loaded || bb_pause_active() || injected_frames || !frames || frames>600)return false;
#ifdef BB_RETRO_SPEED
 if(!loop_running)return false;   /* the Continue question: ui-key reaches the menu, not the game */
#endif
 for(unsigned i=0;i<10;i++)if(!strcmp(name,names[i])){injected=keys[i];injected_frames=frames;return true;}
#ifdef BB_RETRO_SPEED
 /* The two hotkey pairs, held as a player would (fast forward toggles on each press, rewind steps while held). */
 /* "rewind:90" holds the pair for 90 frames (ui-key sends one). */
 if(!strncmp(name,"ff",2) || !strncmp(name,"rewind",6)){
  bool rw=name[0]=='r';const char *colon=strchr(name,':');
  if((colon?(size_t)(colon-name):strlen(name))!=(rw?6u:2u))return false;
  unsigned hold=colon?(unsigned)strtoul(colon+1,NULL,10):frames;
  if(!hold || hold>600)return false;
  injected=input_hotkey_mask(rw);injected_frames=hold;return injected!=0;
 }
#endif
 return false;
}
static void event(APT_HookType type,void *unused)
{
 (void)unused;
 if(type==APTHOOK_ONSUSPEND || type==APTHOOK_ONSLEEP || type==APTHOOK_ONEXIT)bb_pause_suspend(!host.stalled);
 if(type==APTHOOK_ONRESTORE || type==APTHOOK_ONWAKEUP)bb_pause_restore();
}
/* The battery file and the state files' base for one content key. */
static bool save_paths(const bbp_game *game)
{
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(game->progress_dir){
  int battery=bbp_path(battery_path,sizeof(battery_path),BBP_BATTERY,game,0,NULL);
  int state=bbp_path(state_base,sizeof(state_base),BBP_STATE_BASE,game,0,NULL);
  return battery>=0 && battery<(int)sizeof(battery_path) && state>=0 && state<(int)sizeof(state_base);
 }
#endif
 return bbp_path(battery_path,sizeof(battery_path),BBP_BATTERY,game,0,NULL)<(int)sizeof(battery_path) &&
  bbp_path(state_base,sizeof(state_base),BBP_STATE_BASE,game,0,NULL)<(int)sizeof(state_base);
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE static __attribute__((optimize("Oz"))) bool save_directory(char out[PATH_LEN],const bbp_game *game)
{
 int length=bbp_path(out,PATH_LEN,BBP_FOLDER_SAVES,game,0,NULL);
 return length>=0 && length<PATH_LEN;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool install_progress(const bbp_game *game,const char *controls_key,bb_retro_desc *config)
{
 if(!save_paths(game))return false;
 bbp_game controls={.system=game->system,.key=controls_key,.progress_dir=game->progress_dir};
 bb_controls_device_open_game(&bb_active_controls,&controls,false);
 bb_controls_map(&bb_active_controls,config->keys,&config->turbo_a_key,&config->turbo_b_key);
 bbp_make_folders(BBP_FOLDER_SAVES,game,false);
 bbp_make_folders(BBP_FOLDER_STATES,game,false);
 return true;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool settle_progress(const bb_launch *launch,const char *listed_key,
 bbp_game *game,bb_retro_desc *config,char save_dir[PATH_LEN],char folder[PATH_LEN],
 bool (*resolve)(const bb_launch *,const char *,char *,size_t))
{
 if(!resolve)return !strcmp(listed_key,launch->id.key) || save_paths(game);
 if(!resolve(launch,listed_key,folder,PATH_LEN))return false;
 game->progress_dir=*folder?folder:NULL;
 if(!save_directory(save_dir,game) || !install_progress(game,listed_key,config))return false;
 host.dirty=true; /* apply the settled game's palette on the first frame */
 return true;
}
BB_MENU_CODE static __attribute__((optimize("Oz"))) bool prepare_progress(const bb_launch *l,const bb_retro_desc *desc,
 bbp_game *game,bb_retro_desc *config,char save_dir[PATH_LEN],
 const bb_retro_progress *progress,bool settle_after_open)
{
 *game=(bbp_game){.system=desc->system->id,.key=l->id.key,.save_dir=l->save_dir};
 *config=*desc;
 config->save_dir=save_dir;
 game->progress_dir=progress?progress->folder:NULL;
 if(!save_directory(save_dir,game))return false;
 if(settle_after_open)return true;
 if(!game->progress_dir && desc->system->settings_open)desc->system->settings_open(l->id.key);
 return install_progress(game,l->id.key,config);
}
#else
static BB_MENU_CODE bool prepare_progress(const bb_launch *l,const bb_retro_desc *desc,
 bbp_game *game,bb_retro_desc *config,char save_dir[PATH_LEN])
{
 *game=(bbp_game){.system=desc->system->id,.key=l->id.key,.save_dir=l->save_dir};
 bbp_path(save_dir,PATH_LEN,BBP_FOLDER_SAVES,game,0,NULL);
 if(l->save_dir)game->save_dir=save_dir;
 *config=*desc;
 config->save_dir=save_dir;
 bb_controls_device_open(&bb_active_controls,desc->system->id,l->id.key,false);
 bb_controls_map(&bb_active_controls,config->keys,&config->turbo_a_key,&config->turbo_b_key);
 if(desc->system->settings_open)desc->system->settings_open(l->id.key);
 if(!save_paths(game))return false;
 bbp_make_folders(BBP_FOLDER_SAVES,game,false);
 bbp_make_folders(BBP_FOLDER_STATES,game,false);
 return true;
}
#endif

#if defined(__3DS__) && defined(BB_RETRO_SPEED)
static int compact_fps;
#endif

static void report_sample(double interval,unsigned frames,unsigned drawn,unsigned shown,
 uint64_t emu_ticks,uint64_t present_ticks)
{
#if defined(__3DS__) && defined(BB_RETRO_SPEED)
 if(compact_fps){
  statsview_sample sample={.elapsed=(unsigned)(interval*1000+.5),.target=host.av.timing.fps,.frames=frames,.shown=shown};
  statsview_update(&sample);
  if(statsview_redraw(0))g_bottom_dim.fresh=true;
 }
#endif
 char stats[256];audio_stats(stats,sizeof(stats));
 char fields[160];snprintf(fields,sizeof(fields),"audio_frames=%llu audio_nonzero=%llu audio_hash=%08lx pictures=%u presented=%u",
  (unsigned long long)host.audio_frames,(unsigned long long)host.audio_nonzero,(unsigned long)host.audio_hash,drawn,shown);
 dev_system_sample(host.desc->system->id,interval,frames,drawn,shown,
  frames?emu_ticks*1000.0/((double)SYSCLOCK_ARM11*frames):0,
  shown?present_ticks*1000.0/((double)SYSCLOCK_ARM11*shown):0,
  stats,host.av.timing.fps,fields);
#ifdef BB_RETRO_LAYERED_PICTURE
 if(stereo_ops)stereo_ops->report();
#endif
}
static uint32_t prepare_frame(const bb_retro_desc *desc,uint32_t held)
{
 if(desc->common_settings) {
  screen_size=bb_setting(desc->system,0);bool next_filter=bb_setting(desc->system,1);muted=!bb_setting(desc->system,2);
  if(ready && filter!=next_filter && video_gpu_accepting() && video_gpu_retire()){C3D_TexSetFilter(&texture,next_filter?GPU_LINEAR:GPU_NEAREST,next_filter?GPU_LINEAR:GPU_NEAREST);}
  filter=next_filter;
 }
#ifdef BB_RETRO_LAYERED_PICTURE
 if(stereo_ops)stereo_ops->disarm();   /* replay and fast-forward extra frames use the mono path */
#endif
 held=speed_pre(held);
#ifdef BB_RETRO_LAYERED_PICTURE
 if(stereo_ops)stereo_ops->prepare(speed_icon == 0,desc->system->stereo_available && desc->system->stereo_available());
#endif
 return held;
}

/* The bottom screen's idle dim is the shared one (bottom_dim.h): awake again whenever play (re)starts. */
static inline void retro_dim_reset(void)
{
#ifdef __3DS__
#ifdef BB_RETRO_SPEED
 compact_fps=speed_cfg.fps_row && bb_setting(host.desc->system,speed_cfg.fps_row)>0;
 if(compact_fps){
  statsview_context(&compact_fps,false,NULL);
  statsview_begin(host.desc->system->name);
  return;   /* The statsview_begin hook also starts the idle timer. */
 }
#endif
 bottom_dim_begin(config_auto_dim());
#endif
}

#ifdef __3DS__
/* The dark play panel: Pause, Faster, and Rewind when it is on. The console has every button these games
 * use, so the bar is all there is. */
static void retro_panel(r15_play_panel *m, bool *rw_ok)
{
 bool rw_on = false;
 *rw_ok = false;
#ifdef BB_RETRO_SPEED
 *rw_ok = rewind_state == BB_RETRO_REWIND_ON;
 rw_on = bb_speed_rewinding();
#endif
 play_panel_start(m);
 play_panel_cell(m, "ff", R15_ACT_ICON_FF, "Faster", speed_fast());
 if (*rw_ok) play_panel_cell(m, "rewind", R15_ACT_ICON_REWIND, "Rewind", rw_on);
}
#endif

static bool retro_touch_pause(void)
{
#ifdef __3DS__
 bool woke = false;
 if (g_bottom_dim.enabled && bottom_dim_hide_touch((input_keys_held() & KEY_TOUCH) != 0, &woke)) return false;   /* the touch that wakes the screen does nothing else */
 if (!(input_keys_down() & KEY_TOUCH)) return false;
 touchPosition tp; hidTouchRead(&tp);
 r15_play_panel m;
 bool rw_ok;
 retro_panel(&m, &rw_ok);
 r15_play_panel_geo geo;   /* a new touch only (the runner acts on the down edge) */
 r15_play_panel_geometry(&m, &geo);
 int hit = r15_play_panel_hit(&m, &geo, (float)tp.px, (float)tp.py, NULL, NULL);
 if (hit == R15_PP_HIT_CELL + PLAY_CELL_PAUSE) return true;
 if (hit == R15_PP_HIT_CELL + 1) {        /* Faster */
#ifdef BB_RETRO_SPEED
  uint32_t mask = input_hotkey_mask(0);
  if (mask) { injected = mask; injected_frames = 1; }
  else { if (!speed_fast()) bb_speed_ff_next(); bb_speed_pause(0); }
#endif
  return false;
 }
 if (hit == R15_PP_HIT_CELL + 2 && rw_ok) {   /* Rewind (>= 8 frames > Old 3DS step_frames=6) */
#ifdef BB_RETRO_SPEED
  uint32_t mask = input_hotkey_mask(1);
  if (mask) { injected = mask; injected_frames = 10; }
  else if (bb_speed_back() == BB_SPEED_RESTART) {
   if (bb_retro_ctr_finish_failed_rewind()) speed_say(UI_REWIND_RESTARTED);
   else speed_say(UI_REWIND_RESTART_TO_CONTINUE);
  }
#endif
  return false;
 }
 return false;
#else
 return (input_keys_down() & KEY_TOUCH) != 0;
#endif
}

static void retro_draw_bottom(void *unused)
{
 (void)unused;
#ifdef __3DS__
 r15_play_panel m;
 bool rw_ok;
 retro_panel(&m, &rw_ok);
 r15_play_panel_draw(&m);
#ifdef BB_RETRO_SPEED
 if(compact_fps){
  statsview_bar_side(m.mirrored);
  statsview_draw_corner();
 }
#endif
 if (g_bottom_dim.enabled) bottom_dim_veil();
#else
 ui_game_blank(NULL);
#endif
}

/* The play screen is static: it changes only with the speed marks, compact counter and idle dim. It is drawn
 * once when play (re)starts, then only when one of those changed (the bottom render target keeps the picture). */
#ifdef __3DS__
extern u32 ui_resume_pending;   /* ui_pause.h: a screen swap / the return-from-Pause fade is running while non-zero */
#endif
static bool retro_bottom_wanted(void)
{
#ifdef __3DS__
 bool rewinding=false;
#ifdef BB_RETRO_SPEED
 rewinding=bb_speed_rewinding();
#endif
 /* While the return-from-Pause fade (or any screen swap) runs, the compositor shades what was drawn: keep drawing,
  * and once more when it has ended, so the bar never keeps the shade (the PlayStation loop does the same). */
 static bool was_fading RUNNER_SESSION;
 bool fading=__atomic_load_n(&ui_resume_pending,__ATOMIC_ACQUIRE)!=0, last=was_fading && !fading;
 was_fading=fading;
 bool marks=bottom_dim_wanted((unsigned)speed_fast()|(unsigned)rewinding<<1);
 return marks || fading || last;
#else
 return true;
#endif
}

static void present_frame(uint64_t emu_cost,uint64_t *drawn,uint64_t *shown,uint64_t *present_ticks)
{
 uint64_t present_cost=0;
 bool shown_now=false;
 if(host.picture){
  ++*drawn;
  if(!host.skip && video_gpu_accepting() && !bb_exit_abandoned()){
   uint64_t present_start=ticks();
   ui_begin();video_present(false,draw,retro_bottom_wanted()?retro_draw_bottom:NULL,NULL);
   present_cost=ticks()-present_start;*present_ticks+=present_cost;
   shown_now=video_gpu_accepting();
   *shown+=shown_now;
  }
 }
#ifdef BB_RETRO_LAYERED_PICTURE
 if(stereo_ops)stereo_ops->measure(emu_cost+present_cost,emu_cost-(upload_cost<emu_cost?upload_cost:emu_cost),
                                  shown_now,ui_wants_3d);
#else
 (void)emu_cost;
#endif
}

/* A battery (or clock) file that is damaged and has no good copy (bb_save.h): the same question and words as GBA's
 * (systems/gba/gba.c save_damaged_ask, which stays there so the GBA frame code keeps its place). The damaged file is set
 * aside as .bad, never deleted; Back returns to the shelf. Remote test loads never wait: a backup is put back, else Back.
 * Words in the layout's gaps, not in this file's string pool. */
BB_MENU_CONST static const char damage_head[]="Game save problem",damage_back[]="B  Back",damage_empty[]="A  Start empty",
 damage_clock_head[]="Game clock problem",damage_clock[]="The game's clock file is damaged. Start the clock over? "
 "The damaged file stays on the SD card as .bad.",damage_clock_go[]="A  Start over",
 damage_copy[]="This game's save is damaged. A copy from %s is in Backups.",damage_restore[]="A  Restore",
 damage_other[]="B  Other choices",damage_empty_too[]="Start with an empty save instead? The damaged file stays on the SD card as .bad.",
 damage_alone[]="This game's save is damaged and has no good backup. Start with an empty save? "
 "The damaged file stays on the SD card as .bad.",
 foreign_head[]=Q_FOREIGN_TITLE,foreign_restore[]=Q_FOREIGN_BODY,foreign_alone[]=Q_FOREIGN_ALONE,foreign_use[]=Q_USE_IT,
 foreign_restore_word[]=Q_RESTORE_BACKUP,foreign_empty[]=Q_START_EMPTY,foreign_back[]=Q_BACK,
 damage_declined[]="retro: quit at the damaged-save question\n";
BB_MENU_CODE static int damage_foreign(const bb_save_damage *d)
{
 const char *words[4];int answers[4],n=0;
 words[n]=foreign_use;answers[n++]=BB_DAMAGE_USE;
 words[n]=foreign_empty;answers[n++]=BB_DAMAGE_EMPTY;
 if(d->backup){words[n]=foreign_restore_word;answers[n++]=BB_DAMAGE_RESTORE;}
 int safe=n-(d->backup?1:0);   /* Restore, or Back when there is no backup */
 words[n]=foreign_back;answers[n++]=BB_DAMAGE_BACK;
 int i=ui_confirm_pick_n(foreign_head,d->backup?foreign_restore:foreign_alone,words,n,safe);
 return i<0?BB_DAMAGE_BACK:answers[i];
}
BB_MENU_CODE static int damage_ask(const bb_save_damage *d)
{
#if BB_PROGRESS_PATHS
 if(dev_remote_game())return bb_save_damage_for_remote(*d).backup?BB_DAMAGE_RESTORE:BB_DAMAGE_BACK;
#else
 if(dev_remote_game())return d->backup?BB_DAMAGE_RESTORE:BB_DAMAGE_BACK;
#endif
 if(d->foreign && !d->clock)return damage_foreign(d);
 if(d->clock)return ui_confirm_destructive(damage_clock_head,damage_clock,damage_clock_go,damage_back,false)?BB_DAMAGE_EMPTY:BB_DAMAGE_BACK;
 if(d->backup){
  char when[40],msg[200];ui_format_when(when,sizeof(when),d->when);
  snprintf(msg,sizeof(msg),damage_copy,when);
  if(ui_confirm_destructive(damage_head,msg,damage_restore,damage_other,false))return BB_DAMAGE_RESTORE;
 }
 return ui_confirm_destructive(damage_head,d->backup?damage_empty_too:damage_alone,damage_empty,damage_back,false)?BB_DAMAGE_EMPTY:BB_DAMAGE_BACK;
}
/* bb_save_begin with that question; false = no start. The player's Back is a quit (error empty), not a failure. */
BB_MENU_CODE static bool save_begin(const bb_save_config *saves,char *error,size_t cap,bool *declined)
{
 bb_save_on_damage(damage_ask);
 bool ok=bb_save_begin(saves,error,cap);
 bb_save_on_damage(NULL);
 *declined=!ok && (!cap || !error[0]);
 if(*declined){
  log_printf(damage_declined);
  bb_continue_went_back();   /* nothing was played: the shell keeps the Continue picture, last game and play log */
 }
 return ok;
}
static BB_MENU_CODE void note_started_game(const bb_launch *l,const char *system,const char *title)
{
 if(bb_save_stopped())return;
 char metadata[128];
 snprintf(metadata,sizeof(metadata),"%s:%s",system,l->entry&&l->entry->key[0]?l->entry->key:l->id.key);
 playlog_begin(metadata);
 home_note_game(l->path,title,title,"continue");
}
static inline __attribute__((always_inline)) bool load_content(const char *path,
 const bb_retro_desc *desc,void **rom,size_t *size)
{
 (void)desc;
 FILE *file=fopen(path,"rb");
 if(!file)return false;
 if(fseek(file,0,SEEK_END)){fclose(file);return false;}
 long len=ftell(file);
 if(len<=0 || len>16*1024*1024 || fseek(file,0,SEEK_SET)){fclose(file);return false;}
 *size=(size_t)len;
 bool ok=true;
 if(READS_CONTENT(desc)){*rom=malloc(*size);ok=*rom && fread(*rom,1,*size,file)==*size && !ferror(file);}
 fclose(file);
 return ok;
}

/* Keep the original runner lifetime and give the compiler the same call
 * graph for the session's static state. */
static inline __attribute__((always_inline)) bb_run_result finish_run(void *rom,aptHookCookie *cookie,
 char *error,size_t cap,bb_run_result result,const char *start_refusal)
{
 speed_end();
 bool execution_ok=bb_save_runnable();
 const char *restore_error="Postcard load failed. Restart the game to continue.";
#ifdef BB_RETRO_SPEED
 if(rewind_failed)restore_error=UI_REWIND_RESTART_TO_CONTINUE;
#endif
 bool saved=bb_save_end(!memory_end(error,cap,&result) && !host.stalled && execution_ok);
 bool stopped=bb_save_take_stopped();
 aptUnhook(cookie);playlog_end();
 if(picture_memory){linearFree(picture_memory);picture_memory=NULL;}
 if(sound){audio_pause(true);audio_exit();sound=false;}
 release_texture();
 bb_cheats_close(&cheats);bb_retro_close(&host);free(rom);dev_game_ended(saved);
 if(!stopped && saved)return result;
 snprintf(error,cap,"%s",start_refusal?start_refusal:stopped?bb_save_continue_failed:
          execution_ok?"Could not save battery. Retry from your collection.":restore_error);
 return BB_RUN_FAILED;
}

static inline struct retro_system_info start_info(const bb_retro_desc *desc)
{
 log_printf("retro: start system=%s\n",desc->system->id);
 screen_size=desc->screen_size;filter=desc->filter;muted=false;
 struct retro_system_info info={0};desc->core->get_system_info(&info);
 log_printf("retro: core info fullpath=%d\n",info.need_fullpath);
 return info;
}

static inline void start_devices(aptHookCookie *cookie)
{
 ready=false;
 sound=!sw_nosound && audio_init(host.av.timing.sample_rate);
 if(sound)audio_pause(false);
 injected_frames=0;
 ui_wants_3d=false;
 aptHook(cookie,event,NULL);
}

/* Apply the system's launch policy before the pause menu can open cheats. */
static inline __attribute__((always_inline)) void open_launch_cheats(const bb_retro_desc *desc,
 const bb_launch *launch,const bbp_game *game,void *rom,size_t size)
{
#ifdef BB_RETRO_CONTENT_BUFFER
 if(desc->cart_cheats) {
  const bb_retro_cart_cheats *c=desc->cart_cheats;
  bb_cheats_open_attached(&cheats,game,desc->core->cheat_reset,desc->core->cheat_set,
                          c->db_path,c->db_key,c->max_active,c->valid);
  return;
 }
#endif
#ifdef BB_RETRO_EXPLICIT_CHEATS
 if(!desc->system->cheats)return;
#endif
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 open_core_cheats(desc,game,rom,size,launch->path);
#else
 (void)game;
 open_core_cheats(desc,launch->id.key,rom,size,launch->path);
#endif
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE static bb_run_result run(const bb_launch *l,const bb_retro_desc *desc,const bb_retro_progress *progress,
 char *error,size_t cap,void *rom,size_t size)
#elif defined(BB_RETRO_CONTENT_BUFFER)
BB_MENU_CODE static bb_run_result run(const bb_launch *l,const bb_retro_desc *desc,char *error,size_t cap,void *rom,size_t size)
#else
bb_run_result bb_retro_ctr_run(const bb_launch *l,const bb_retro_desc *desc,char *error,size_t cap)
#endif
{
 struct retro_system_info info=start_info(desc);
#if !defined(BB_RETRO_CONTENT_BUFFER) && (!defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS)
 void *rom=NULL;size_t size=0;
#endif
 MEMORY_BEGIN();
 bb_loading_tick(false);
 if(!info.need_fullpath && !rom && !load_content(l->path,desc,&rom,&size))goto failed;
 bb_retro_services services={ticks,SYSCLOCK_ARM11,sleep_ticks,upload,audio,log_line};
 struct retro_game_info game={.path=l->path,.data=rom,.size=size};
 char save_dir[PATH_LEN],key0[BB_KEY_LEN];
 bbp_game game_files;
 bb_retro_desc config;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bool settle_after_open=progress && progress->resolve;
 if(!prepare_progress(l,desc,&game_files,&config,save_dir,progress,settle_after_open))goto failed;
#else
 if(!prepare_progress(l,desc,&game_files,&config,save_dir))goto failed;
#endif
 snprintf(key0,sizeof(key0),"%s",l->id.key);
 log_printf("retro: content bytes=%u; open\n",(unsigned)size);
 bb_loading_report(340,610,750,false);
 if(!bb_retro_open(&host,&config,&services,&game)){if(memory_refused(&host,rom,error,cap))return BB_RUN_FAILED;goto failed;}
 if(memory_refused(&host,rom,error,cap))return BB_RUN_FAILED;
 bb_loading_report(610,920,1250,false);
 /* The adapter may settle the key of the bytes the core really runs (Game Boy): the files follow it. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 char folder[PATH_LEN];
 if(!settle_progress(l,key0,&game_files,&config,save_dir,folder,
                     settle_after_open?progress->resolve:NULL))goto progress_failed;
#else
 if(strcmp(key0,l->id.key) && !save_paths(&game_files)){bb_retro_close(&host);goto failed;}
#endif
 log_printf("retro: loaded fps=%.8f\n",host.av.timing.fps);
 open_launch_cheats(desc,l,&game_files,rom,size);
 picture_memory=linearAlloc(BB_THUMB_BYTES);   /* NULL: saves without pictures */
 bb_save_config saves={.system=desc->system,.key=l->id.key,.battery_path=battery_path,
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  .history_key=game_files.progress_dir && progress?progress->owner_key:NULL,
#endif
  .state_base=state_base,.identity=l->id.crc,.writer_core=g_new3ds?2:1,.notice=save_notice,.restored=restored,
  .picture=picture,.picture_buffer=picture_memory,.played=playlog_played};
 bb_pause_config pause={.system=desc->system,.title=l->entry?l->entry->title:l->id.key,
  .draw_game=draw,.pause=pause_audio,.rebase=rebase,.reset=reset};
 bb_pause_begin(&pause);
 cheats_settle();   /* cheats saved as on that no longer fit (Game Boy builds; nothing elsewhere) */
 bb_cheats_leave(&cheats);   /* what the launch read of the player's file does not stay in memory for the game (a cheats screen in play reads it again) */
#ifdef BB_PICTURE_LOSS_KEEP
 if(desc->big_content_rules)bb_save_picture_loss_next();
#endif
 bool declined;
 bb_loading_tick(false);
 if(!save_begin(&saves,error,cap,&declined)){if(picture_memory)linearFree(picture_memory);picture_memory=NULL;bb_cheats_close(&cheats);bb_retro_close(&host);free(rom);return declined?BB_RUN_QUIT:BB_RUN_FAILED;}
 aptHookCookie cookie;
 start_devices(&cookie);
 int answer=!l->remote && !l->resume && !l->postcard && bb_save_continue_present(BB_SLOT_CONTINUE)?bb_pause_prompt():BB_CONTINUE_ASK;
 bool resume=!l->remote && (l->resume || l->postcard || answer==BB_CONTINUE_YES), back=answer==BB_CONTINUE_BACK;   /* Back: nothing runs */
 bb_loading_report(920,960,500,false);
 bool state_ok=l->slot>=0?(bb_slot_file(l->slot)>=0 && bb_save_state((unsigned)bb_slot_file(l->slot),false)):!resume || bb_save_state(BB_SLOT_CONTINUE,false);
 const char *start_refusal=state_launch_refusal(&back);
 if(l->postcard && !state_ok){back=true;bb_continue_went_back();start_refusal=UI_PC_START_FAILED;}
 if(sound)audio_pause(false);
 if(!back)note_started_game(l,desc->system->id,pause.title);
 dev_game_started(l->path,state_ok);
 speed_begin(back);
 uint64_t report=ticks(),report_frames=0,report_drawn=0,report_shown=0;
 uint64_t drawn=0,shown=0,emu_ticks=0,present_ticks=0;
 bb_run_result result=BB_RUN_QUIT;
#ifdef BB_RETRO_SPEED
 bool battery_warning=false;
#endif
 retro_dim_reset();
 while(!back && bb_save_runnable() && !aptShouldClose() && aptMainLoop()){
  if(dev_tick(true))break;
#ifdef BB_RETRO_SPEED
  bool battery_failed=bb_save_failed();
  if(battery_failed && !battery_warning)speed_say("Could not save. Check the SD card before quitting.");
  battery_warning=battery_failed;
#endif
  input_poll();uint32_t held=input_keys_held();
  int remote_ui=dev_ui_pending();
  unsigned actions=bb_controls_actions(&bb_active_controls,held,input_keys_down(),&held);
  if(actions&6) {
   stereo_menu_enter();speed_menu_enter();
   flush_picture();
   bb_pause_quick((actions&2)!=0);
   rebase();held=0;injected_frames=0;
   report=ticks();report_frames=host.frames;report_drawn=drawn;report_shown=shown;emu_ticks=present_ticks=0;
   speed_menu_leave();retro_dim_reset();   /* as after the pause menu: fast forward ends, the held hotkeys wait for a release */
  }
  if((actions&1) || retro_touch_pause() || remote_ui==DEV_UI_PAUSE || remote_ui==DEV_UI_SETTINGS || remote_ui==DEV_UI_STATES){
   if(remote_ui!=DEV_UI_NONE)dev_ui_take();
   stereo_menu_enter();speed_menu_enter();
   flush_picture();
   if(bb_pause_run())break;
   host.dirty=true;   /* an option may have changed in the pause menu (a Game Boy's Palette): the core reads them again */
   bb_controls_map(&bb_active_controls,config.keys,&config.turbo_a_key,&config.turbo_b_key);
   rebase();held=0;injected_frames=0;report=ticks();report_frames=host.frames;
   report_drawn=drawn;report_shown=shown;emu_ticks=present_ticks=0;
   speed_menu_leave();retro_dim_reset();
  }
  if(!bb_save_runnable()){result=BB_RUN_FAILED;break;}
  if(injected_frames){held|=injected;injected_frames--;}
  held=prepare_frame(desc,held);
#ifdef BB_RETRO_SPEED
  if(!bb_save_runnable()){result=BB_RUN_FAILED;break;}
#endif
#ifdef BB_RETRO_LAYERED_PICTURE
  upload_cost=0;
#endif
  uint64_t emu_start=ticks();
  if(!bb_retro_step(&host,held)){result=host.stalled?BB_RUN_STALLED:BB_RUN_QUIT;break;}
  uint64_t emu_cost=ticks()-emu_start;
  emu_ticks+=emu_cost;
  if(!video_gpu_accepting() || bb_exit_abandoned() || MEMORY_FAILED())break;   /* back to the library with the message, everything given back below */
  speed_post();
  present_frame(emu_cost,&drawn,&shown,&present_ticks);
  if(SAVE_DUE())bb_save_queue();
  bb_session_tick();
  uint64_t now=ticks();
  if(now-report>=SYSCLOCK_ARM11){
   unsigned interval_frames=host.frames-report_frames;
   report_sample((now-report)/(double)SYSCLOCK_ARM11,interval_frames,drawn-report_drawn,shown-report_shown,
                 emu_ticks,present_ticks);
   emu_ticks=present_ticks=0;
   report=now;report_frames=host.frames;report_drawn=drawn;report_shown=shown;
   speed_report(interval_frames);
  }
  if(!speed_fast())bb_retro_pace(&host);
 }
 return finish_run(rom,&cookie,error,cap,result,start_refusal);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
progress_failed:
 bb_retro_close(&host);free(rom);
 if(bbp_route_declined && bbp_route_declined())return BB_RUN_QUIT;   /* Back on a save card: no error */
 snprintf(error,cap,"Could not read the save files. Keep them and check the SD card.");
 return BB_RUN_FAILED;
#endif
failed:
 free(rom);snprintf(error,cap,"Could not load core or content");return BB_RUN_FAILED;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
bb_run_result bb_retro_ctr_run_progress(const bb_launch *l,const bb_retro_desc *desc,const bb_retro_progress *progress,
 char *error,size_t cap,void *rom,size_t size)
{
 return run(l,desc,progress,error,cap,rom,size);
}

bb_run_result bb_retro_ctr_run(const bb_launch *l,const bb_retro_desc *desc,char *error,size_t cap)
{
 return run(l,desc,NULL,error,cap,NULL,0);
}

#ifdef BB_RETRO_CONTENT_BUFFER
bb_run_result bb_retro_ctr_run_buffered(const bb_launch *l,const bb_retro_desc *desc,char *error,size_t cap,void *rom,size_t size)
{
 return run(l,desc,NULL,error,cap,rom,size);
}
#endif
#else
#ifdef BB_RETRO_CONTENT_BUFFER
bb_run_result bb_retro_ctr_run(const bb_launch *l,const bb_retro_desc *desc,char *error,size_t cap)
{
 return run(l,desc,error,cap,NULL,0);
}

bb_run_result bb_retro_ctr_run_buffered(const bb_launch *l,const bb_retro_desc *desc,char *error,size_t cap,
                                       void *rom,size_t size)
{
 return run(l,desc,error,cap,rom,size);
}
#endif
#endif
