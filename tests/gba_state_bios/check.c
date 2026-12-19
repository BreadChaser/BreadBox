/* GPL-2.0-or-later. GBA states made under one BIOS and loaded under another (gba_state_bios.c), on the real core.
 * check CART DIR JIT: DIR/a and DIR/b hold two different BIOS files (gba_bios.bin), DIR/r the stand-in with the retail
 * BIOS's layout (known to the check by its CRC-32 in this build), DIR/empty none; DIR/cartN.gba are cart.S built with
 * MODE=N (see cart.S). States are saved at
 * frame 120 (the cart waits for VBlank in the BIOS, so the CPU is halted inside it) under BIOS file A, file B and the
 * built-in BIOS, then loaded into other sessions. The cart counts frames in EWRAM: after a good load it counts on
 * exactly as the run that made the state (60 frames later, the same count). */
#include <libretro.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "gba_state_bios.h"
time_t time(time_t *out) {time_t v=1700000000;if(out)*out=v;return v;}
extern void retro_set_run_guard(bool (*guard)(void));
extern uint32_t reg[], reg_mode[7][7];
extern unsigned char iwram[];
static const char *system_dir, *bios, *drc;
static bool env(unsigned cmd,void *p)
{
 if(cmd==RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)return *(enum retro_pixel_format *)p==RETRO_PIXEL_FORMAT_RGB565;
 if(cmd==RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY){*(const char **)p=system_dir;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE){*(bool *)p=false;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_CAN_DUPE){*(bool *)p=true;return true;}
 if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE){
  struct retro_variable *v=p;
  const char *const options[][2]={{"gpsp_drc",drc},{"gpsp_bios",bios},{"gpsp_boot_mode","game"},
   {"gpsp_sound_rate","32768"},{"gpsp_rtc_time_source","deterministic"},{"gpsp_frameskip","disabled"}};
  v->value=NULL;
  for(size_t i=0;i<sizeof(options)/sizeof(options[0]);i++)if(!strcmp(v->key,options[i][0]))v->value=options[i][1];
  return v->value!=NULL;
 }
 return false;
}
static void video(const void *p,unsigned w,unsigned h,size_t pitch){(void)p;(void)w;(void)h;(void)pitch;}
static size_t audio(const int16_t *s,size_t n){(void)s;return n;}
static void sample(int16_t l,int16_t r){(void)l;(void)r;}
static void poll(void){}
static int16_t input(unsigned port,unsigned device,unsigned index,unsigned id){(void)port;(void)device;(void)index;(void)id;return 0;}
static double frame_start;
static bool tripped;
static double now(void){struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);return ts.tv_sec+ts.tv_nsec*1e-9;}
static bool guard(void){if(now()-frame_start>2.0)tripped=true;return tripped;}   /* a frame that never ends: frozen */
static unsigned char cart[1<<16];
static size_t cart_len;
static const char *cart_path;
static void use_cart(const char *path)
{
 cart_path=path;FILE *f=fopen(path,"rb");cart_len=f?fread(cart,1,sizeof(cart),f):0;
 if(!f||!cart_len||fclose(f)){fprintf(stderr,"cart %s\n",path);exit(2);}
}
static volatile uint32_t *counter;
static uint32_t launch_choice;
static void start(const char *option,const char *dir)
{
 bios=option;system_dir=dir;gba_state_bios_folder(dir);gba_state_bios_session();
 gba_state_bios_request(launch_choice);
 retro_set_environment(env);retro_set_video_refresh(video);retro_set_audio_sample_batch(audio);
 retro_set_audio_sample(sample);retro_set_input_poll(poll);retro_set_input_state(input);
 retro_init();
 struct retro_game_info game={.path=cart_path,.data=cart,.size=cart_len};
 if(!retro_load_game(&game)){fprintf(stderr,"load_game\n");exit(2);}
 counter=retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
 retro_set_run_guard(guard);
}
static void stop(void){retro_unload_game();retro_deinit();}
static const char *replace_at_open,*replacement;
FILE *__real_fopen(const char *,const char *);
FILE *__wrap_fopen(const char *path,const char *mode)
{
 if(replace_at_open && !strcmp(path,replace_at_open)){
  if(rename(replacement,path))abort();
  replace_at_open=NULL;
 }
 return __real_fopen(path,mode);
}
static void write_bios(const char *path,const unsigned char *bytes,size_t n)
{
 FILE *f=fopen(path,"wb");
 if(!f || fwrite(bytes,1,n,f)!=n || fclose(f))abort();
}
static void bad_bios_launches(const char *a,const char *root)
{
 unsigned char image[GBA_BIOS_SIZE+1];
 char path[600],next[600];
 snprintf(path,sizeof(path),"%s/gba_bios.bin",a);
 FILE *f=fopen(path,"rb");
 if(!f || fread(image,1,GBA_BIOS_SIZE,f)!=GBA_BIOS_SIZE || fclose(f) || image[0]!=0x18)abort();
 start("official",a);
 launch_choice=gba_state_bios_file_crc();
 if(!launch_choice)abort();
 stop();
 snprintf(path,sizeof(path),"%s/bad/gba_bios.bin",root);
 snprintf(next,sizeof(next),"%s/bad/replacement",root);
 image[GBA_BIOS_SIZE]=0;
 for(unsigned i=0;i<3;i++){
  write_bios(path,image,i==0?1:i==1?sizeof(image):GBA_BIOS_SIZE);
  if(i==2){
   image[GBA_BIOS_SIZE-1]^=1;
   write_bios(next,image,GBA_BIOS_SIZE);
   replace_at_open=path;replacement=next;
  }
  char dir[600];snprintf(dir,sizeof(dir),"%s/bad",root);
  start("auto",dir);
  if(!gba_state_bios_launch_failed() || gba_state_bios_file_crc() || replace_at_open)abort();
  stop();
 }
 launch_choice=0;
 puts("PASS: gpSP uses Built-in before the first frame for a one-byte BIOS, oversized BIOS, and BIOS replaced at open");
}
/* Frames counted by the cart over n frames; a frame stopped by the guard counts as frozen (returns -1). */
static int frames(unsigned n)
{
 uint32_t before=counter[0];
 for(unsigned i=0;i<n;i++){tripped=false;frame_start=now();retro_run();if(tripped)return -1;}
 return (int)(counter[0]-before);
}
static size_t size;
typedef struct {void *state;uint32_t after;} saved_t;
static int failures;

static void require_irq_wait(unsigned mode)
{
 uint32_t frame[6];
 memcpy(frame, iwram + 0x8000 + 0x7f88, sizeof(frame));
 bool irq_mode=mode==6;
 if ((reg[17]&15)!=(irq_mode?1u:0u) || (irq_mode?reg[13]:reg_mode[1][5])!=0x03007f88 ||
     (irq_mode?reg[14]:reg_mode[1][6])!=0x138 || reg[15]<0x08000000 || frame[5]>=0x4000) {
  fprintf(stderr,"fixture %u: expected an IRQ handler that interrupted BIOS code\n",mode);
  exit(3);
 }
}

/* Save at frame 120: the state, stamped as the app stamps it, and what the cart counts 60 frames later. */
static saved_t save(const char *option,const char *dir,unsigned irq_wait_mode)
{
 start(option,dir);
 if(frames(120)<100){fprintf(stderr,"cart does not count under %s %s\n",option,dir);exit(3);}
 if(irq_wait_mode)require_irq_wait(irq_wait_mode);
 size=retro_serialize_size();saved_t s={malloc(size),0};
 if(!s.state || !retro_serialize(s.state,size)){fprintf(stderr,"serialize\n");exit(3);}
 gba_state_bios_stamp(s.state,size);
 frames(60);s.after=counter[0];
 stop();
 return s;
}
static void apply_state(const void *state)
{
 const char *why;
 gba_state_bios_verdict v=gba_state_bios_check(state,size,&why);
 if(v==GBA_STATE_BIOS_REFUSE || why)abort();
 if(!retro_unserialize(state,size)){fprintf(stderr,"unserialize\n");exit(4);}
 if(!gba_state_bios_switch(v)){fprintf(stderr,"switch\n");exit(4);}
}
/* Into the running session, as the app's load does (check, load, switch); the verdict and the reason. */
static gba_state_bios_verdict load_into(const void *state,const char **why)
{
 gba_state_bios_verdict v=gba_state_bios_prepare(state,size,why);
 if(v!=GBA_STATE_BIOS_REFUSE)apply_state(state);
 return v;
}
static void expect(const char *what,gba_state_bios_verdict v,gba_state_bios_verdict want,long count,long want_count,const char *why)
{
 bool ok=v==want && count==want_count && (want==GBA_STATE_BIOS_REFUSE)==(why!=NULL);
 printf("%s %s: verdict %d, count %ld (want %d, %ld)%s%s\n",ok?"ok  ":"FAIL",what,v,count,want,want_count,why?": ":"",why?why:"");
 failures+=!ok;
}
/* One state into a fresh session: the count 60 frames after the load (or after the refusal, the session's own: one a
 * frame, or with any_count only that the game runs on, for a cart whose count depends on the BIOS). */
static bool any_count;
static void into(const char *what,const char *option,const char *dir,saved_t s,gba_state_bios_verdict want)
{
 start(option,dir);frames(30);
 const char *why;gba_state_bios_verdict v=gba_state_bios_prepare(s.state,size,&why);
 if(v==want && v!=GBA_STATE_BIOS_REFUSE)apply_state(s.state);
 uint32_t own=counter[0];int ran=frames(60);
 long count=ran<0?-1:(long)counter[0];
 long want_count=want!=GBA_STATE_BIOS_REFUSE?(long)s.after:any_count?(count>(long)own?count:-2):(long)own+60;
 expect(what,v,want,count,want_count,why);
 stop();
}
static saved_t unstamped(saved_t s)
{
 saved_t u={malloc(size),s.after};memcpy(u.state,s.state,size);
 for(size_t i=size-64;i<size-1;i++)((unsigned char *)u.state)[i]=0;   /* the end of the padding, where the stamp was */
 return u;
}

static void stub_refusals(saved_t interrupted,const char *none)
{
 start("builtin",none);
 unsigned char *state=malloc(size);
 if(!state)exit(3);
 static const uint32_t pcs[]={0x128,0x134,0x138,0x13c};
 for(unsigned i=0;i<sizeof(pcs)/sizeof(pcs[0]);i++){
  if(!retro_unserialize(interrupted.state,size))exit(3);
  reg[15]=pcs[i];
  if(reg[15]==0x128 || reg[15]==0x13c){reg[13]=0x03007fa0;reg[14]=0x1b8;}
  if(!retro_serialize(state,size))exit(3);
  const char *why;
  gba_state_bios_verdict verdict=gba_state_bios_prepare(state,size,&why);
  char label[72];
  snprintf(label,sizeof(label),"older state in IRQ stub at %03x after interrupting Halt",(unsigned)pcs[i]);
  expect(label,verdict,GBA_STATE_BIOS_REFUSE,0,0,why);
 }
 free(state);
 stop();
}

int main(int argc,char **argv)
{
 if(argc!=4)return 2;
 setvbuf(stdout,NULL,_IONBF,0);
 use_cart(argv[1]);
 drc=atoi(argv[3])?"enabled":"disabled";
 static char a[512],b[512],r[512],none[512],oversized[512];
 snprintf(a,sizeof(a),"%s/a",argv[2]);snprintf(b,sizeof(b),"%s/b",argv[2]);snprintf(r,sizeof(r),"%s/r",argv[2]);
 snprintf(none,sizeof(none),"%s/empty",argv[2]);
 snprintf(oversized,sizeof(oversized),"%s/oversized",argv[2]);
 bad_bios_launches(a,argv[2]);
 saved_t sa=save("official",a,0),si=save("builtin",none,0);
 /* Without the check (every build before it), interpreter only: the recompiler can spin in translated code there
  * without ever reaching the frame guard. */
 if(!atoi(argv[3])){
  start("builtin",none);frames(30);retro_unserialize(sa.state,size);long ra=frames(60)<0?-1:(long)counter[0];stop();
  start("official",a);frames(30);retro_unserialize(si.state,size);long rb=frames(60)<0?-1:(long)counter[0];stop();
  printf("raw (no check): file-A state on the built-in BIOS counts %ld (made run: %u); built-in state on file A %ld (made run: %u)\n",
         ra,sa.after,rb,si.after);
 }
 const gba_state_bios_verdict LOAD=GBA_STATE_BIOS_LOAD,BUILTIN=GBA_STATE_BIOS_USE_BUILTIN,FILE_=GBA_STATE_BIOS_USE_FILE,REFUSE=GBA_STATE_BIOS_REFUSE,
  TRANSLATE=GBA_STATE_BIOS_TRANSLATE;
 into("file-A state, file A here (same BIOS)","official",a,sa,LOAD);
 into("file-A state, no BIOS file (built-in session)","builtin",none,sa,REFUSE);
 into("file-A state, file B here","official",b,sa,REFUSE);
 into("file-A state, oversized copy on the card","builtin",oversized,sa,REFUSE);
 into("file-A state, built-in session, file A on the card","builtin",a,sa,FILE_);
 into("built-in state, file A session","official",a,si,BUILTIN);
 /* Undo after a switch: load the built-in state into a file-A session, then the file-A state again */
 {
  start("official",a);frames(30);
  const char *why;gba_state_bios_verdict v=load_into(si.state,&why);frames(10);
  expect("Undo: built-in state into a file-A session",v,BUILTIN,0,0,why);
  v=load_into(sa.state,&why);int ran=frames(60);
  expect("Undo: then the file-A state again (file A on the card)",v,FILE_,ran<0?-1:(long)counter[0],(long)sa.after,why);
  v=load_into(si.state,&why);ran=frames(60);
  expect("Undo: and the built-in state once more",v,BUILTIN,ran<0?-1:(long)counter[0],(long)si.after,why);
  stop();
 }
 /* States made before stamps (0.9.4): halted inside the BIOS */
 into("older built-in state, file A session","official",a,unstamped(si),BUILTIN);
 into("older file-A state, built-in session","builtin",none,unstamped(sa),REFUSE);
 into("older file-A state, file A here","official",a,unstamped(sa),LOAD);
 into("older built-in state, built-in session","builtin",none,unstamped(si),LOAD);
 /* States made with the retail BIOS (its stand-in), loaded where it is not: translated to the built-in BIOS, the game
  * counts on exactly as the run that made the state; a state inside a BIOS routine is refused. The state's bytes are
  * never changed (the file keeps its BIOS tag). */
 static const char *const how[]={"waiting in VBlankIntrWait","halted in Halt","in IRQ with game registers equal to 0x138",
  "inside a slow BIOS call","waiting with game stack and LR equal to 0x138","in Thumb IntrWait with game stack equal to 0x170",
  "in IRQ mode after interrupting Halt","in System mode after interrupting Halt"};
 for(unsigned m=0;m<sizeof(how)/sizeof(how[0]);m++){
  char path[600],what[200];snprintf(path,sizeof(path),"%s/cart%d.gba",argv[2],m);use_cart(path);
  saved_t sr=save("official",r,m>=6?m:0);
  gba_state_bios_verdict want=m==3 || m>=6?REFUSE:TRANSLATE;
  unsigned char *copy=malloc(size);memcpy(copy,sr.state,size);
  any_count=m==3;   /* SWI 0x0B is the stand-in's slow call; other BIOSes return at once */
  snprintf(what,sizeof(what),"retail state %s, built-in session",how[m]);into(what,"builtin",none,sr,want);
  snprintf(what,sizeof(what),"retail state %s, another BIOS file here",how[m]);into(what,"official",a,sr,want);
  any_count=false;
  snprintf(what,sizeof(what),"retail state %s, retail BIOS here (control)",how[m]);into(what,"official",r,sr,LOAD);
  if(memcmp(copy,sr.state,size)){printf("FAIL the state's bytes changed (%s)\n",how[m]);failures++;}
  if(m!=3){
   saved_t old=unstamped(sr);
   snprintf(what,sizeof(what),"older retail state %s, built-in session",how[m]);into(what,"builtin",none,old,want);
   free(old.state);
  }
  if(m==6)stub_refusals(sr,none);
  free(copy);
  free(sr.state);
 }
 if(failures){fprintf(stderr,"%d case(s) failed\n",failures);return 1;}
 puts("PASS: same BIOS loads; a missing or different unknown BIOS file is refused with a reason and the game runs on; built-in and file states switch the session's BIOS both ways and continue exactly (Undo too); older unstamped states halted in a BIOS are told apart; retail-BIOS states translate to the built-in BIOS and continue exactly (BIOS waits, Halt, inside the game's IRQ handler; older ones too) without changing the state's bytes, and one inside a BIOS routine is refused");
 return 0;
}
