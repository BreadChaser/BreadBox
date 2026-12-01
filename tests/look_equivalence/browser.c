/* The real folder browser reads isolated folders and writes its real config. */
#define _GNU_SOURCE
#define BB_BROWSER_EQ
#include "dialogs.c"
#include "devtools.h"
#include "breadbox_formats.h"
#include "bb_index.h"
static unsigned chosen;
const char *slow_mode_notice(bool full){return NULL;}
int dev_ui_take(void){return 0;}
bool bb_formats_match(const char *name){return strstr(name,".gba") || strstr(name,".cue");}
void bb_formats_systems(char *out,size_t n){snprintf(out,n,"PlayStation, Game Boy Advance");}
void bb_games_dir_chosen(void){chosen++;}
bool bb_index_root_normalize(const char *path,char *out,size_t n){snprintf(out,n,"%s",path);return true;}
#define entry_t browser_entry_t
#define join browser_join
#include "../../app/services/app_version.c"
#include "../../app/ui/browser.c"
#undef join
#undef entry_t
static void run_case(const char *name,const char *keys)
{
 char path[512]={0};setup(name,keys);bool answer=browser_run(path,sizeof(path));
 printf("%u %s answer=%d path=%s root=%s chosen=%u sound=%u\n",step++,name,answer,path,g_cfg.games_dir,chosen,sound);
}
int main(int argc,char **argv)
{
 assert(argc==2&&!FT_Init_FreeType(&ft));assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 config_reset_defaults();g_cfg.theme=theme_from_saved_id(argv[1]);
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(PSX3D_DIR,0700);mkdir("sdmc:/roms",0700);mkdir("sdmc:/roms/PS1",0700);mkdir("sdmc:/roms/GBA",0700);
 FILE *f=fopen("sdmc:/roms/GBA/Test.gba","wb");assert(f);fputs("rom",f);fclose(f);snprintf(g_cfg.games_dir,sizeof(g_cfg.games_dir),"sdmc:/roms");
 /* The first line stays whole and on screen for every version label shape (review of 7c5fb681): a long one
  * shrinks the line, never cuts "games." off. */
 static const char *const labels[]={"0.9.5","0.9.4.18","0.9.18.63","test build","test build 16790"};
 for(unsigned i=0;i<sizeof(labels)/sizeof(*labels);i++) {
  char line[UI_BROWSER_INTRO_CHARS];
  int n=snprintf(line,sizeof(line),UI_BROWSER_INTRO,labels[i]);
  assert(n>0 && (size_t)n<sizeof(line) && strstr(line,"games."));
  float size=browser_intro_size(line);
  assert(ui_text_width(NULL,size,line)<=UI_BROWSER_INTRO_WIDTH+0.5f && size>=UI_FONT_META*UI_TEXT_FLOOR);
 }
 run_case("folder-navigation","..d.d.r.l.y.b.b..b");
 run_case("folder-choose","..a");
 run_case("folder-launch","..d.a....");
 /* R (a page down onto the game) and A in one poll, "Use this folder" lit: the page only, nothing launches */
 {char path[512]={0};snprintf(g_cfg.games_dir,sizeof(g_cfg.games_dir),"sdmc:/roms/GBA");g_cfg.last_dir[0]=0;
  setup("folder-page-with-a","..P..b..b");bool answer=browser_run(path,sizeof(path));
  printf("%u folder-page-with-a answer=%d path=%s\n",step++,answer,path);assert(!path[0]);
  snprintf(g_cfg.games_dir,sizeof(g_cfg.games_dir),"sdmc:/roms");g_cfg.last_dir[0]=0;}
 int row_y=theme_is_room()?UI_ROOM_CARD_ROWS_Y+UI_CARD_ROW/2:UI_LIST_TOP+UI_LIST_ROW/2;
 fake_touch=(touchPosition){100,row_y};
 run_case("folder-touch","..t.t.b");
 /* Back from a two-row child into an eight-row parent: the cursor lands on the child's folder, fully in view,
    and the very next press acts on it (the Room sheet starts at that row, not the child's offset). */
 mkdir("sdmc:/roms/many",0700);
 for(char c='a';c<='h';c++){char d[64];snprintf(d,sizeof(d),"sdmc:/roms/many/%c",c);mkdir(d,0700);}
 mkdir("sdmc:/roms/many/h/x",0700);mkdir("sdmc:/roms/many/h/y",0700);
 /* and a child as long as its parent: ten rows each */
 for(char c='a';c<='i';c++){char d[64];snprintf(d,sizeof(d),"sdmc:/roms/many/g/%c",c);mkdir(d,0700);}
 for(char c='i';c<='j';c++){char d[64];snprintf(d,sizeof(d),"sdmc:/roms/many/%c",c);mkdir(d,0700);}
 snprintf(g_cfg.games_dir,sizeof(g_cfg.games_dir),"sdmc:/roms/many");g_cfg.last_dir[0]=0;
 run_case("folder-back-long","..d.d.d.d.d.d.d.d.r..l.r..l.b.b");
 load_dir("sdmc:/roms/many/h");go_up();
 assert(sel==8 && !strcmp(entries[sel-1].name,"h"));
 if(theme_is_room()) {   /* the sheet starts where the parent's own target puts that row: in view, A acts at once */
  assert(fabsf(lst.scroll-ui_room_card_target(sel,nentries+1))<.001f && lst.scroll==lst.scroll_target);
  int first,last;ui_room_card_visible(lst.scroll,nentries+1,&first,&last);
  assert(first<=sel && sel<=last && lst.hl==sel && ui_room_card_focus(lst.scroll,nentries+1,sel)==sel);
 }
 /* the frames after Back: the sheet stays where it was put (no slide from the top), for a long child too */
 for(int child=0;child<2;child++) {
  load_dir(child?"sdmc:/roms/many/g":"sdmc:/roms/many/h");go_up();
  const char *want=child?"g":"h";assert(!strcmp(entries[sel-1].name,want));
  const float put=lst.scroll;
  for(int frame=0;frame<3;frame++) {
   ui_card_update(&lst,sel,nentries+1);
   if(theme_is_room()){assert(fabsf(lst.scroll-put)<.001f);int first,last;ui_room_card_visible(lst.scroll,nentries+1,&first,&last);assert(first<=sel && sel<=last);}
  }
 }
 return 0;
}
