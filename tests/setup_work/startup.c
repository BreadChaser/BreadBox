#include <assert.h>
#include <stdbool.h>
#include <stddef.h>

typedef void *Thread;
static bool g_new3ds, sw_o3ds;
static int frames, polls, joins, frees, cores, worker;
static bool closed, fail_video, fail_worker, close_during_wait;
static void APT_CheckNew3DS(bool *value){*value=true;}
static bool video_init(void){return !fail_video;}
static void ui_init(void){}
static bool bb_platform_menu_running(void){return !closed;}
#define BBP_LIBRARY_INDEX_FILE "index"
#define SAFE_NAME_PRESENT 1
static bool first_scan, no_index, missing, content_started;
static int safe_name(const char *path, void *unused)
{
 assert(!no_index && path && !unused && content_started && !joins);
 return missing ? 0 : SAFE_NAME_PRESENT;
}
static int notebooks, ticks;
static void *boot_forwarder;
static void bb_loading_tick(bool cancel){assert(boot_forwarder && !cancel);ticks++;}
static void home_storage_frame(bool setup){frames++;notebooks+=setup;}
static void boot_mark(const char *label){assert(label && frames);}
static void input_poll(void){polls++;}
static void startup_storage(void *arg){assert(!arg && frames>0);}
static void startup_read_content(void *arg){assert(arg);content_started=true;*(int *)arg=161;}
static Thread threadCreate(void (*run)(void *),void *arg,int stack,int prio,int core,bool detached)
{
 assert(stack>0 && prio>0 && !detached);
 cores=core;
 if(fail_worker)return NULL;
 run(arg);
 return &worker;
}
static int threadJoin(Thread thread,int timeout)
{
 assert(thread==&worker && timeout==(first_scan && !boot_forwarder ? 0 : 16000000));
 if(close_during_wait)closed=true;
 return ++joins<3;
}
static void bb_platform_join_save(Thread thread){assert(thread==&worker && closed);joins=3;}
static bool bb_exit_abandoned(void){return false;}
static void threadFree(Thread thread){assert(thread==&worker && joins>=3);frees++;}

#define BB_MENU_CODE
#include "setup_startup.inc"

int main(void)
{
 assert(startup_storage_with_picture());
 assert(!first_scan && frames==1 && polls==2 && frees==1 && cores==2);

 frames=polls=joins=frees=0;sw_o3ds=true;
 assert(startup_storage_with_picture());
 assert(frames==1 && polls==2 && frees==1 && cores==0);

 frames=polls=joins=frees=0;fail_worker=true;
 assert(!startup_storage_with_picture());
 assert(frames==1 && polls==0 && frees==0);

 assert(!notebooks);
 frames=polls=joins=frees=0;fail_worker=false;missing=true;
 assert(startup_storage_with_picture() && !first_scan && !notebooks);
 frames=polls=joins=frees=0;
 int ready=0;
 assert(startup_wait(startup_read_content,&ready));
 assert(notebooks==3 && ready==161 && frames==3 && polls==2 && frees==1);

 frames=polls=joins=frees=notebooks=0;missing=false;
 assert(startup_wait(startup_read_content,&ready));
 assert(!first_scan && !notebooks && frames==0);

 frames=polls=joins=frees=0;no_index=true;
 assert(startup_wait(startup_read_content,&ready));
 assert(first_scan && notebooks==3);
 frames=polls=joins=frees=notebooks=0;boot_forwarder=&worker;
 assert(startup_wait(startup_read_content,&ready));
 assert(ticks==2 && !notebooks && !frames && frees==1);
 boot_forwarder=NULL;
 frames=polls=joins=frees=0;no_index=false;close_during_wait=true;
 assert(!startup_wait(startup_read_content,&ready));
 assert(frames==0 && polls==0 && frees==1 && closed);

 frames=polls=joins=frees=0;closed=true;
 assert(!startup_storage_with_picture());
 assert(!frames && !polls && !frees);
}
