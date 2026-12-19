/* Exercise the production NES adapter and profile store with a stand-in for the device runner. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "app_policy.h"
#include "bb_index.h"
#include "bb_pause.h"
#include "bb_save.h"
#include "bb_settings.h"
#include "bb_state_disk.h"
#include "gb_mem.h"
#include "nes_blob.h"
#include "nes_cheat_code.h"
#include "retro_ctr.h"
#include "retro_speed.h"

extern const bb_system_t bb_system_nes;
bool bb_core_memory_failed(void);
uint32_t bb_core_cheats_refused(void);
void nes_shelf_settings(const bb_system_t *, const bb_settings_context *, const char *, const char *);
const bb_retro_core bb_retro_nes = {0};
const bb_cheat_ops bb_retro_ctr_cheats = {0};
unsigned char ndrc_bss[4 * 1024 * 1024];
bool g_new3ds;

static size_t expected_rewind;
static const char *expected_region = "NTSC";
static const bb_retro_speed *speed;
static const bb_launch *listed_game;
static const bb_retro_host *running_host;
static const uint8_t pal_state[] = {'N','E','S','S',255,255,255,255,'T','I','M','E',8,0,0,0,0,0,1,0x20,0,0,0,0};
static uint8_t loaded_state[sizeof(pal_state)];
static unsigned core_loads, runner_calls;
static const char *notice;
static const char postcard_magic[8] = {'B','B','S','T','A','T','E','1'};

static struct { void *pointer; size_t size; } linear_blocks[2];
static size_t linear_capacity = 2 * 1024 * 1024;
static size_t linear_used, linear_first_request, linear_peak, expected_linear;
static size_t refused_heap_request;

void *__real_malloc(size_t bytes);
void *__wrap_malloc(size_t bytes)
{
 return refused_heap_request && bytes == refused_heap_request ? NULL : __real_malloc(bytes);
}

void *linearAlloc(size_t bytes)
{
 if(!linear_first_request)
  linear_first_request = bytes;
 if(bytes > linear_capacity - linear_used)
  return NULL;
 for(unsigned i = 0; i < 2; ++i) {
  if(linear_blocks[i].pointer)
   continue;
  void *p = __real_malloc(bytes);
  assert(p);
  linear_blocks[i].pointer = p;
  linear_blocks[i].size = bytes;
  linear_used += bytes;
  if(linear_peak < linear_used)
   linear_peak = linear_used;
  return p;
 }
 abort();
}

void linearFree(void *pointer)
{
 for(unsigned i = 0; i < 2; ++i) {
  if(linear_blocks[i].pointer != pointer)
   continue;
  linear_used -= linear_blocks[i].size;
  linear_blocks[i].pointer = NULL;
  free(pointer);
  return;
 }
 abort();
}

bool bb_nes_blob_load(char *error, size_t cap) { (void)error; (void)cap; return true; }
void bb_nes_blob_unload(void) {}
void log_printf(const char *format, ...) { (void)format; }
bool breadbox_import_busy(void) { return false; }
bool bb_pause_active(void) { return true; }
bool theme_is_room(void) { return false; }
void bb_continue_went_back(void) {}

int bb_index_count(const bb_system_t *system)
{
 assert(system == &bb_system_nes);
 return listed_game ? 1 : 0;
}
bool bb_index_get(const bb_system_t *system, int index, char *path, size_t cap, bb_entry *entry)
{
 assert(bb_index_count(system) == 1 && index == 0);
 assert(snprintf(path,cap,"%s",listed_game->path) < (int)cap);
 *entry=*listed_game->entry;
 return true;
}

static size_t state_size(void) { return sizeof(loaded_state); }
static bool state_save(void *data, size_t cap, size_t *len)
{
 assert(cap >= sizeof(loaded_state));
 memcpy(data,loaded_state,sizeof(loaded_state));
 *len=sizeof(loaded_state);
 return true;
}
static bb_state_result state_load(const void *data, size_t len, bool keep)
{
 assert(!keep && len == sizeof(loaded_state));
 memcpy(loaded_state,data,len);
 ++core_loads;
 return BB_STATE_OK;
}
const bb_save_ops bb_retro_ctr_save_ops = {
 .state_size=state_size,.state_save=state_save,.state_load=state_load
};
const char *bb_state_session_refusal(const bb_system_t *system, const void *data, size_t len, const char **brief)
{
 assert(running_host && system == &bb_system_nes);
 return bb_retro_state_refusal(running_host,data,len,brief);
}
static void save_notice(const char *message) { notice=message; }

static bb_run_result resume_game(const bb_launch *launch, const bb_retro_host *host, char *error, size_t cap)
{
 char base[256], battery[256];
 snprintf(base,sizeof(base),APP_SD_ROOT "/states/nes/%s",launch->id.key);
 snprintf(battery,sizeof(battery),APP_SD_ROOT "/saves/nes/%s.sav",launch->id.key);
 bb_save_config config={.system=host->desc->system,.key=launch->id.key,.identity=launch->id.crc,
  .state_base=base,.battery_path=battery,.notice=save_notice};
 assert(bb_save_begin(&config,error,cap));
 running_host=host;
 bool restored=bb_save_state(BB_SLOT_CONTINUE,false);
 if(bb_save_stopped()) {
  assert(!restored && bb_save_refusal() && !bb_save_runnable());
  snprintf(error,cap,"%s",bb_save_refusal());
 } else {
  assert(restored && bb_save_runnable() && !memcmp(loaded_state,pal_state,sizeof(pal_state)));
  assert(bb_save_exists(2));
  assert(!bb_save_state(2,false) && bb_save_refusal() && notice == bb_save_refusal());
  assert(bb_save_runnable() && !memcmp(loaded_state,pal_state,sizeof(pal_state)));
 }
 assert(bb_save_end(false));
 bb_save_settle();
 running_host=NULL;
 return restored ? BB_RUN_QUIT : BB_RUN_FAILED;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_move.h"
#include "bb_progress_owner.h"
static bool expected_new;
static char last_folder[512];
#endif

void bb_retro_ctr_speed(const bb_retro_speed *value) { speed = value; }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
bb_run_result bb_retro_ctr_run_progress(const bb_launch *launch,const bb_retro_desc *desc,const bb_retro_progress *progress,
 char *error,size_t cap,void *rom,size_t bytes)
#else
bb_run_result bb_retro_ctr_run_buffered(const bb_launch *launch, const bb_retro_desc *desc, char *error, size_t cap,
                                        void *rom, size_t bytes)
#endif
{
 ++runner_calls;
 assert(launch->entry && launch->entry->key[0] && launch->entry->title[0]);
 if(!strcmp(launch->path,"arcade.zip"))
  assert(!strcmp(launch->entry->title,"Test (Europe)"));
 assert(desc->variables && !strcmp(desc->variables[0].key,"quicknes_pal_hint"));
 assert(!strcmp(desc->variables[0].value,expected_region));
 bb_retro_host host = {.desc = desc, .loaded = true, .av.timing.fps = !strcmp(expected_region,"PAL") ? 50 : 60};
 const char *brief = NULL;
 assert((bb_retro_state_refusal(&host,pal_state,sizeof(pal_state),&brief) != NULL) == (host.av.timing.fps == 60));
 assert((brief != NULL) == (host.av.timing.fps == 60));
 assert(desc->system == &bb_system_nes);
 assert(speed && speed->fps_row == 4);
 assert(speed && speed->fast_forward && speed->rewind_bytes == expected_rewind);
 assert(rom && bytes >= 16 + 16384);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(progress && expected_new!=(progress->folder!=NULL))fprintf(stderr,"Progress route for %s: expected %s, got %s\n",launch->path,expected_new?"folder":"loose",progress->folder?progress->folder:"loose");
 assert(progress && expected_new==(progress->folder!=NULL));
 if(expected_new){
  assert(progress->owner_key && strlen(progress->owner_key)==64);
  assert(strlen(progress->folder)<sizeof last_folder);
  strcpy(last_folder,progress->folder);
 }
#endif
 assert(!expected_linear || linear_used == (expected_linear == SIZE_MAX ? 0 : expected_linear));
 bb_nes_header header;
 uint8_t key[16];
 assert(bb_nes_header_read(rom,bytes,bytes,&header));
 bb_nes_cheat_key(key,launch->id.crc,&header);
 const bb_retro_cart_cheats *cheats=desc->cart_cheats;
 assert(cheats && cheats->max_active == 20 && !memcmp(cheats->db_key,key,sizeof(key)));
 assert(cheats->valid("SXIOPO+0003:0A") && !cheats->valid("6003:0A"));
 free(rom);
 return launch->resume ? resume_game(launch,&host,error,cap) : BB_RUN_QUIT;
}

bool bb_retro_ctr_state(int slot, bool save) { (void)slot; (void)save; return false; }
bool bb_retro_ctr_key(const char *key, unsigned frames) { (void)key; (void)frames; return false; }
int bb_retro_ctr_rewind_state(void) { return BB_RETRO_REWIND_OFF; }
bool bb_retro_ctr_finish_failed_rewind(void) { return false; }
const char *bb_pause_hotkey(int index) { (void)index; return ""; }
void bb_pause_notice(const char *text) { (void)text; }
void bb_speed_ff_next(void) {}
int bb_speed_back(void) { return 0; }

static void launch_with(const bb_launch *launch, size_t rewind_bytes)
{
 char error[128];
 expected_rewind = rewind_bytes;
 assert(bb_system_nes.run(launch, error, sizeof(error)) == BB_RUN_QUIT);
 assert(!speed);
}

static uint32_t make_rom(const char *path, uint8_t value, bool trainer, uint8_t prg_banks, uint8_t chr_banks)
{
 unsigned char header[16] = {'N','E','S',26,prg_banks,chr_banks,trainer?4:0};
 unsigned char program[16384] = {value};
 unsigned char graphics[8192] = {value};
 unsigned char trainer_data[512] = {1};
 FILE *file=fopen(path,"wb");
 assert(file && fwrite(header,1,sizeof(header),file)==sizeof(header));
 uint32_t crc=crc32(0,header,sizeof(header));
 if(trainer) {
  assert(fwrite(trainer_data,1,sizeof(trainer_data),file)==sizeof(trainer_data));
  crc=crc32(crc,trainer_data,sizeof(trainer_data));
 }
 for(unsigned i = 0; i < prg_banks; ++i) {
  assert(fwrite(program,1,sizeof(program),file)==sizeof(program));
  crc = crc32(crc,program,sizeof(program));
 }
 for(unsigned i = 0; i < chr_banks; ++i) {
  assert(fwrite(graphics,1,sizeof(graphics),file)==sizeof(graphics));
  crc = crc32(crc,graphics,sizeof(graphics));
 }
 assert(!fclose(file));
 return crc;
}

static void arena_budget(const bb_system_t *sys)
{
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=true;
#endif
 const size_t small = 576 * 1024, runner = 320 * 1024;
 bb_launch test = {.path="arena-small.nes"};
 make_rom(test.path,3,false,1,0);
 assert(sys->identify(test.path,NULL,&test.id,NULL,0));
 linear_first_request = linear_peak = 0;
 linear_capacity = small + runner;
 expected_linear = small;
 launch_with(&test,0);
 assert(!linear_used && linear_first_request == small && linear_peak == small + runner);

 for(unsigned model = BB_OLD; model <= BB_NEW; ++model) {
  const unsigned chr_kib = model == BB_NEW ? 512 : 256;
  const size_t large = (512 + 48 + 128 + 3 * chr_kib) * 1024;
  test.path = model == BB_NEW ? "arena-512.nes" : "arena-256.nes";
  make_rom(test.path,4,false,8,chr_kib/8);
  assert(sys->identify(test.path,NULL,&test.id,NULL,0));
  const bb_budget *budget = &sys->budget[model];
  assert(budget->linear_kib * 1024 == runner);
  assert(bb_budget_fits(budget, 2 * 1024 * 1024, runner, sizeof(ndrc_bss)));
  assert(!bb_budget_fits(budget, 2 * 1024 * 1024, runner - 1, sizeof(ndrc_bss)));
  linear_first_request = linear_peak = 0;
  g_new3ds = model == BB_NEW;
  size_t rewind = g_new3ds ? 1024 * 1024 : 0;
  linear_capacity = large + runner;
  expected_linear = large;
  launch_with(&test,rewind);
  assert(!linear_used && linear_first_request == large && linear_peak == large + runner);
  linear_first_request = linear_peak = 0;
  linear_capacity--;
  expected_linear = SIZE_MAX;
  launch_with(&test,rewind);
  assert(!linear_used && linear_first_request == large && linear_peak == large);
  refused_heap_request = large;
  unsigned prior_calls = runner_calls;
  char error[128];
  assert(sys->run(&test,error,sizeof(error)) == BB_RUN_FAILED);
  assert(strstr(error,"Not enough memory") && runner_calls == prior_calls && !linear_used && !speed);
  refused_heap_request = 0;
 }
 g_new3ds = false;
 expected_linear = 0;
 linear_capacity = 2 * 1024 * 1024;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=false;
#endif
}

static void write_bytes(const char *path, const void *data, size_t bytes)
{
 FILE *f=fopen(path,"wb");
 assert(f && fwrite(data,1,bytes,f)==bytes && !fclose(f));
}

typedef struct {
 bb_state_header header;
 uint8_t payload[sizeof(pal_state)];
} test_postcard;

static void expect_postcard(const char *path, const test_postcard *expected)
{
 test_postcard state;
 FILE *f=fopen(path,"rb");
 assert(f && fread(&state,sizeof(state),1,f)==1 && fgetc(f)==EOF && !fclose(f));
 assert(!memcmp(&state,expected,sizeof(state)));
}

static __attribute__((unused)) void shelf_continue(const bb_system_t *sys)
{
 bb_entry entry;
 bb_launch launch={.path="shelf.nes",.entry=&entry,.resume=true,.slot=-1};
 make_rom(launch.path,5,false,1,0);
 const uint8_t head[16]={'N','E','S',26,1,0};
 bb_probe_input input={.head=head,.head_len=sizeof(head),.size=sizeof(head)+16384,
  .name=launch.path,.path=launch.path};
 assert(sys->probe(&input,&entry) == BB_PROBE_YES);
 assert(sys->identify(launch.path,&entry,&launch.id,NULL,0));
 char key[BB_KEY_LEN+4];
 snprintf(key,sizeof(key),"nes:%s",entry.key);
 bb_settings_context context={.game=true,.path=launch.path,.key=key,.title=entry.title};
 char cont_path[256], card_path[256];
 snprintf(cont_path,sizeof(cont_path),APP_SD_ROOT "/states/nes/%s.state10",launch.id.key);
 snprintf(card_path,sizeof(card_path),APP_SD_ROOT "/states/nes/%s.state2",launch.id.key);
 test_postcard pal={.header={.version=1,.bytes=sizeof(pal_state),
  .identity=launch.id.crc}};
 memcpy(pal.header.magic,postcard_magic,sizeof(pal.header.magic));
 memcpy(pal.payload,pal_state,sizeof(pal_state));
 pal.header.crc=crc32(0,pal.payload,sizeof(pal.payload));
 test_postcard ntsc=pal;
 ntsc.payload[18]=0;
 ntsc.header.crc=crc32(0,ntsc.payload,sizeof(ntsc.payload));
 write_bytes(cont_path,&pal,sizeof(pal));
 write_bytes(card_path,&ntsc,sizeof(ntsc));

 assert(sys->shell->continue_path(launch.path,NULL,NULL,NULL));
 char error[200];
 assert(sys->run(&launch,error,sizeof(error)) == BB_RUN_FAILED && !core_loads);
 assert(strstr(error,"Change Region") && !speed);
 expect_postcard(cont_path,&pal);

 listed_game=&launch;
 nes_shelf_settings(sys,&(bb_settings_context){0},NULL,NULL);
 nes_shelf_settings(sys,&context,"Auto","PAL");
 nes_shelf_settings(sys,&context,"PAL",NULL);
 listed_game=NULL;
 expected_region="PAL";
 launch_with(&launch,0);
 assert(core_loads == 1);
 expect_postcard(cont_path,&pal);
 expect_postcard(card_path,&ntsc);
 expected_region="NTSC";
}

static void legacy_progress(const bb_launch *first, uint32_t legacy_crc)
{
 const char *saves=APP_SD_ROOT "/saves/nes", *states=APP_SD_ROOT "/states/nes";
 assert(!mkdir(APP_SD_ROOT "/saves",0777) && !mkdir(saves,0777));
 assert(!mkdir(APP_SD_ROOT "/states",0777) && !mkdir(states,0777));
 char old[16], path[256], archived[256];
 snprintf(old,sizeof(old),"NES-%08lX",(unsigned long)legacy_crc);
 unsigned char ram[8192]={123};
 snprintf(path,sizeof(path),"%s/%s.sav.bak",saves,old);
 write_bytes(path,ram,sizeof(ram));
 snprintf(path,sizeof(path),"%s/%s.sav",saves,old);
 write_bytes(path,ram,1);   /* damaged primary, recoverable backup */
 struct { bb_state_header h; uint8_t payload[4]; } state={
  .h={.version=1,.bytes=4,.identity=legacy_crc},.payload={1,2,3,4}};
 memcpy(state.h.magic,postcard_magic,sizeof(state.h.magic));
 state.h.crc=crc32(0,state.payload,sizeof(state.payload));
 snprintf(path,sizeof(path),"%s/%s.state10",states,old);
 write_bytes(path,&state,sizeof(state));
 snprintf(path,sizeof(path),"%s/%s.state2.bak",states,old);
 write_bytes(path,&state,sizeof(state));
 uint32_t stamp[]={state.h.crc,1234};
 snprintf(path,sizeof(path),"%s/%s.state2.time",states,old);
 write_bytes(path,stamp,sizeof(stamp));
 struct { char magic[8]; uint32_t crc,saved,played; uint16_t w,h,pixel; } thumbnail={
  .magic={'B','B','T','H','U','M','B','1'},.crc=state.h.crc,.saved=1234,.w=1,.h=1,.pixel=0xf800};
 snprintf(path,sizeof(path),"%s/%s.state2.thm",states,old);
 write_bytes(path,&thumbnail,26);

 assert(first->path && bb_system_nes.shell->continue_path(first->path,NULL,NULL,NULL));
 assert(!bb_save_continue_read(&bb_system_nes,&first->id,NULL,NULL,NULL));
 launch_with(first,0);
 assert(bb_system_nes.shell->continue_path(first->path,NULL,NULL,NULL));
 assert(bb_save_continue_read(&bb_system_nes,&first->id,NULL,NULL,NULL));
 snprintf(path,sizeof(path),"%s/%s.sav",saves,first->id.key);
 FILE *f=fopen(path,"rb");
 assert(f && fgetc(f)==123 && !fclose(f));
 ram[0]=200;
 write_bytes(path,ram,sizeof(ram));
 uint32_t copied[2], copied_crc;
 snprintf(path,sizeof(path),"%s/%s.state2.time",states,first->id.key);
 f=fopen(path,"rb");
 assert(f && fread(copied,sizeof(copied),1,f)==1 && !fclose(f) && !memcmp(copied,stamp,sizeof(stamp)));
 snprintf(path,sizeof(path),"%s/%s.state2.thm",states,first->id.key);
 f=fopen(path,"rb");
 assert(f && !fseek(f,8,SEEK_SET) && fread(&copied_crc,sizeof(copied_crc),1,f)==1 &&
        !fclose(f) && copied_crc==state.h.crc);
 snprintf(path,sizeof(path),"%s/%s.state2",states,first->id.key);
 assert(!unlink(path));   /* deleting the copied postcard must not resurrect it */
 launch_with(first,0);
 assert(access(path,F_OK)!=0);
 snprintf(archived,sizeof(archived),"%s/%s.state2.bak",states,old);
 assert(access(archived,F_OK)==0);
 snprintf(path,sizeof(path),"%s/%s.sav",saves,first->id.key);
 f=fopen(path,"rb");
 assert(f && fgetc(f)==ram[0] && !fclose(f));
}

/* NES provides the runner's memory hooks when the other loadable core is SNES. */
static void memory_hooks(void)
{
 bb_gb_mem_open(NULL, 0);
 assert(!bb_core_memory_failed());
 assert(bb_core_cheats_refused() == 0);
 bb_gb_mem_refuse_cheat(3);
 assert(bb_core_cheats_refused() == (1U << 3));
 assert(bb_core_cheats_refused() == 0);
 bb_gb_mem_fail("test failure", 64);
 assert(bb_core_memory_failed());
 bb_gb_mem_stats stats;
 bb_gb_mem_close(&stats);
 assert(stats.failed && stats.failed_request == 64);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static unsigned unreadable_notices;
static void count_notice(bbm_notice what,void *ctx)
{
 (void)ctx;
 if(what==BBM_NOTICE_UNREADABLE) unreadable_notices++;
}

static void new_progress(const bb_launch *game)
{
 char settings_path[640],point[640];
 snprintf(settings_path,sizeof settings_path,"%s/Settings.ini",last_folder);
 snprintf(point,sizeof point,"%s/Slot 1/Continue.state",last_folder);
 assert(access(settings_path,F_OK)==0);
 char loose[512];
 assert(bbp_path(loose,sizeof loose,BBP_PROFILE,BBP_GAME("nes",game->id.key),0,"settings")>0);
 assert(access(loose,F_OK)!=0);

 test_postcard continue_state={.header={.version=1,.bytes=sizeof(pal_state),.identity=game->id.crc}};
 memcpy(continue_state.header.magic,postcard_magic,sizeof(postcard_magic));
 memcpy(continue_state.payload,pal_state,sizeof(pal_state));
 continue_state.header.crc=crc32(0,continue_state.payload,sizeof(continue_state.payload));
 write_bytes(point,&continue_state,sizeof continue_state);
 assert(bb_system_nes.shell->continue_path(game->path,NULL,NULL,NULL));

 char renamed[512];
 assert(bbp_game_folder_path(renamed,sizeof renamed,bb_system_nes.name,"My renamed game",game->id.key));
 assert(!rename(last_folder,renamed));
 assert(bb_system_nes.shell->continue_path(game->path,NULL,NULL,NULL));
 assert(bb_system_nes.shell->settings_route(game->path,game->id.key,false));
 assert(bb_system_nes.setting_value(2)==0);
 launch_with(game,0);
 assert(!strcmp(last_folder,renamed));

 char old[512],error[128];
 snprintf(old,sizeof old,BBP_OLD_SAVES("nes") "/%s.sav.bad",game->id.key);
 write_bytes(old,"old bytes",9);
 assert(!bb_system_nes.shell->continue_path(game->path,NULL,NULL,NULL));
 /* Only a parked damaged copy there (no usable primary or backup): told once, nothing changed, current plays. */
 static const bbm_cards cards={.notice=count_notice};
 bbm_set_cards(&cards);
 assert(bb_system_nes.run(game,error,sizeof error)!=BB_RUN_FAILED && unreadable_notices==1);
 bbp_session_end();
 assert(bb_system_nes.run(game,error,sizeof error)!=BB_RUN_FAILED && unreadable_notices==1);
 bbp_session_end();
 bbm_set_cards(NULL);
 FILE *file=fopen(old,"rb");
 assert(file && fgetc(file)=='o' && !fclose(file));
}

static void legacy_recovery_only(void)
{
 uint32_t crc=make_rom("recovery.nes",4,false,1,0);
 bb_launch game={.path="recovery.nes"};
 assert(bb_system_nes.identify(game.path,NULL,&game.id,NULL,0));
 char path[512];
 snprintf(path,sizeof path,BBP_OLD_SAVES("nes") "/NES-%08lX.sav.bak",(unsigned long)crc);
 unsigned char ram[8192]={123};
 write_bytes(path,ram,sizeof ram);
 expected_new=false;
 launch_with(&game,1024*1024);
 assert(!access(path,F_OK));
 char target[512];
 assert(bbp_path(target,sizeof target,BBP_BATTERY,BBP_GAME("nes",game.id.key),0,NULL)>0);
 FILE *file=fopen(target,"rb");
 assert(file && fgetc(file)==123 && !fclose(file));
}
#endif

int main(void)
{
 memory_hooks();
 assert(!mkdir("sdmc:", 0777) && !mkdir("sdmc:/3ds", 0777) && !mkdir(APP_SD_ROOT, 0777));
 const bb_system_t *sys = &bb_system_nes;
 sys->settings_open(NULL);
 for(unsigned i=0;i<sys->nsettings;i++)assert(strcmp(sys->settings[i].key,"audio"));
 assert(sys->nsettings == 7 && sys->setting_value(0) == 1 && !sys->setting_value(1));
 assert(sys->settings[0].category == BB_CAT_DISPLAY);
 assert(sys->settings[0].nvalues == 3 && sys->settings[1].kind == BB_SET_TOGGLE);
 assert(sys->settings[2].kind == BB_SET_TOGGLE && sys->settings[2].category == BB_CAT_SAVES);

 assert(!strcmp(sys->settings[4].key,"show_fps") && sys->settings[4].category==BB_CAT_DISPLAY);
 assert(!sys->setting_value(4));
 sys->setting_change(4,1);
 assert(sys->setting_value(4)==1);
 sys->setting_clear(4);
 assert(!sys->setting_value(4));
 uint32_t old=make_rom("first.nes",1,false,1,0);
 make_rom("second.nes",2,false,1,0);
 make_rom("wrapped.nes",1,true,1,0);
 bb_launch first={.path="first.nes"}, second={.path="second.nes"}, wrapped={.path="wrapped.nes"};
 uint8_t header[16]={'N','E','S',26,1,0};
 bb_probe_input input={.head=header,.head_len=sizeof(header),.size=sizeof(header)+16384,.name=first.path};
 bb_entry item, other;
 input.path="one/first.nes";
 assert(sys->probe(&input,&item)==BB_PROBE_YES && !strcmp(item.title,"first") && item.key[0]);
 input.path="two/first.nes";
 assert(sys->probe(&input,&other)==BB_PROBE_YES && strcmp(other.key,item.key));
 input.size--;assert(sys->probe(&input,&item)==BB_PROBE_NO);
 assert(sys->identify(first.path,NULL,&first.id,NULL,0) && sys->identify(second.path,NULL,&second.id,NULL,0) &&
        sys->identify(wrapped.path,NULL,&wrapped.id,NULL,0));
 assert(first.id.crc==wrapped.id.crc && !strcmp(first.id.key,wrapped.id.key) && first.id.crc!=second.id.crc);
 arena_budget(sys);
 legacy_progress(&first,old);
#if !defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS
 shelf_continue(sys);
#endif
 bb_launch archived={.path="arcade.zip"};
 assert(sys->identify(archived.path,NULL,&archived.id,NULL,0));
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=true;
#endif
 const bb_setting_desc *region = &sys->settings[3];
 assert(region->kind == BB_SET_CHOICE && region->nvalues == 3 && region->flags == BB_SET_GAME_ONLY);
 expected_region = "PAL";
 launch_with(&archived,0);    /* Auto reads the member's name. */
 sys->setting_change(3,1);
 assert(sys->setting_value(3) == 1);
 expected_region = "NTSC";
 launch_with(&archived,0);
 sys->setting_clear(3);
 bb_launch conflicting = archived;
 conflicting.path = "arcade (Europe).zip";
 assert(sys->identify(conflicting.path,NULL,&conflicting.id,NULL,0));
 launch_with(&conflicting,0);  /* The member says USA. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=false;
#endif
 launch_with(&first,0);
 sys->setting_change(3,-1);
 expected_region = "PAL";
 launch_with(&first,0);
 sys->setting_clear(3);
 expected_region = "NTSC";
 launch_with(&first,0);
 sys->setting_change(2, 1);   /* Save an Old 3DS exception for only the first cartridge. */
 assert(sys->setting_value(2) == 1);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=true;
#endif
 launch_with(&second, 0);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=false;
#endif
 launch_with(&first, 512 * 1024);

 g_new3ds = true;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=true;
#endif
 launch_with(&second, 1024 * 1024);
 sys->setting_change(2, 1);
 assert(sys->setting_value(2) == 0);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=false;
#endif
 launch_with(&first, 1024 * 1024);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 expected_new=true;
#endif
 launch_with(&second, 0);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 new_progress(&second);
 legacy_recovery_only();
 puts("NES legacy aliases, owner resolution, renamed settings and Continue PASS");
#endif
 puts("NES production settings schema and model/game-specific rewind on launch PASS");
 puts("NES settings, shelf Continue region recovery, preserved postcards and launch memory PASS");
}
