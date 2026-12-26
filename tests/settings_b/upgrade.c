/* Both executables run this exact contract on one card. The first writes
 * through the released readers/writers. Only the candidate edits the card. */
#define main host_main
#include "upgrade_host.c"
#undef main
#include "bb_profile.h"
bool ps1_3d_available(void){return true;}
void sfx_play(int n){(void)n;}
void sfx_now(int n){(void)n;}
void sfx_default(int n){(void)n;}
void sfx_cancel(void){}
void sfx_flush(void){}
void sfx_new_frame(void){}
bool sfx_close_said(void){return false;}
#include "gb_schema.inc"
int main(int argc,char **argv)
{
 assert(argc==3);
 int dim=atoi(argv[1]),phase=atoi(argv[2]);
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(PSX3D_DIR,0700);
 mkdir(PSX3D_DIR "/games",0700);
 defaults_init(PSX3D_DEFAULTS);
 config_load();
 bb_profile p;
 unsigned n=sizeof settings/sizeof *settings;
 if(!phase){
  config_auto_dim_set(dim);
  g_cfg.smooth=0;config_user_changed("smooth");
  g_cfg.show_fps=1;config_user_changed("show_fps");config_save();
  config_game_begin("Atlas");
  gamecfg_set_int("smooth",1);config_game_end();
  bb_profile_open(&p,"gb","settings",NULL,settings,n,BB_NEW);
  assert(bb_profile_set(&p,0,2) && bb_profile_set(&p,1,1));
  bb_profile_open(&p,"gb","settings","Atlas",settings,n,BB_NEW);
  assert(bb_profile_set(&p,2,2));
  return 0;
 }
 assert(config_auto_dim()==dim && config_setting_changed("auto_dim_bottom"));
 assert(!g_cfg.smooth && g_cfg.show_fps==1);
 assert(config_setting_changed("smooth") && config_setting_changed("show_fps"));
 config_game_begin("Atlas");
 assert(g_cfg.smooth==1 && config_game_differs("smooth"));
 assert(g_cfg.show_fps==1 && !config_game_differs("show_fps"));
 config_game_end();
 bb_profile_open(&p,"gb","settings","Atlas",settings,n,BB_NEW);
 assert(p.value[0]==2 && p.value[1]==1 && p.value[2]==(phase==2?1:2));
 assert(p.system_values==3 && p.overrides==4);
 assert(!strcmp(bb_profile_source(&p,2),"Source: This game"));
 assert(!strcmp(bb_profile_source(&p,0),"Source: System defaults"));
#ifdef CANDIDATE
 assert(phase==1 && p.value[n-1]==BB_DIM_AUTO);
 assert(bb_profile_set(&p,2,1));
 config_save();
#endif
 printf("0.9.6 settings and sources dim=%d phase=%d PASS\n",dim,phase);
}
