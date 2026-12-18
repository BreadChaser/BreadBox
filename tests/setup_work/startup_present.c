/* Exercise the production storage presenter with recording render targets. */
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#define BB_MENU_CODE
typedef unsigned u32;typedef unsigned long long u64;
typedef struct {int id;} C3D_RenderTarget;
static C3D_RenderTarget top_t={1},bottom_t={2},*top=&top_t,*bottom=&bottom_t;
static C3D_RenderTarget right_t={3}, *top_r=&right_t;
static bool stereo_on;
static char log_[256];
#define LOG(c) do{size_t n=strlen(log_);log_[n]=c;log_[n+1]=0;}while(0)
static bool gspHasGpuRight(void){return true;}
static bool C3D_FrameBegin(int f){(void)f;LOG('B');return true;}
static void C3D_FrameEnd(int f){(void)f;LOG('E');}
static u32 C2D_Color32(int r,int g,int b,int a){return (u32)(r|g<<8|b<<16|(u32)a<<24);}
static void C2D_TargetClear(C3D_RenderTarget *t,u32 c){assert(c==0xff000000u);LOG(t==top?'c':t==top_r?'r':'C');}
static void C2D_SceneBegin(C3D_RenderTarget *t){LOG(t==top?'s':t==top_r?'R':'S');}
static void top_begin(C3D_RenderTarget *t){C2D_SceneBegin(t);}
static u64 svcGetSystemTick(void){return 0;}
static u64 frame_end_tick;
static void gspWaitForVBlank(void){LOG('V');}
static bool ready;static int progress,old_card;
static bool bb_r15_ui_ready(void){return ready;}
static void r15_draw_progress_screen(const char *t,const char *m,int p,bool c){(void)p;(void)c;assert(!strcmp(t,"Setup") && !strncmp(m,"Checking SD card",16));progress++;LOG('n');}
static u64 osGetTime(void){return 0;}
static void ui_room_card_starting(const char *t,const char *m){(void)t;(void)m;old_card++;}   /* the layout of its own that was drawn first */
#define __3DS__ 1
#include "video_startup.inc"
#include "startup_bottom.inc"

int main(void)
{
 video_startup_present(NULL);
 assert(!strcmp(log_,"BcsCSEV"));
 stereo_on=true;
 log_[0]=0;
 video_startup_present(NULL);
 assert(!strcmp(log_,"BcsrRCSEV"));
 log_[0]=0;
 video_startup_present(storage_bottom);
 assert(!progress && !old_card && !strcmp(log_,"BcsrRCSEV"));
 ready=true;
 log_[0]=0;
 video_startup_present(storage_bottom);
 assert(progress==1 && !old_card);
 assert(!strcmp(log_,"BcsrRCSnEV"));
 puts("Startup clears both screens and every active eye to opaque black PASS");
}
