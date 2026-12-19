#!/usr/bin/env python3
"""Production projection, visibility cache, cell sizing/LRU and bake scheduler.
Only GPU paint, covers, clock and the current pose are host substitutes."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
s=(root/'app/ui/shelf_scene.c').read_text()
sp=(root/'app/ui/shelf_scene_spines.c').read_text()
ns={"__file__":str(root/"tests/room/camera.py")}
exec((root/'tests/room/camera.py').read_text().split('with tempfile.TemporaryDirectory()')[0],ns)
prefix=ns['prefix'].replace('float x,t,h,w;','float x,t,h,w; const char *title; int cover,row; const void *system; unsigned color,accent; bool nocover,logo; char key[8];')
prefix=prefix.replace('float end,hmax;','float end,hmax,s;').replace('float cur;','float cur,zoom;')
prefix+=r'''
#include <stdint.h>
#include <stdarg.h>
typedef uint64_t u64;typedef unsigned u32;typedef uint8_t u8;
typedef struct {int unused;} C3D_Tex,Tex3DS_SubTexture;
#define ATLAS 512
#define MAX_CELLS 64
#define ROOM_BOXES 31
#define BAKES_PER_FRAME 1
#define K 1
#define SYSCLOCK_ARM11 1000000
#define GPU_ALWAYS 0
#define GPU_WRITE_COLOR 0
#define GPU_GEQUAL 0
#define GPU_WRITE_ALL 0
#define SHELF_ALL 0
static struct {
 unsigned frame;int cell_row,cell_key,cw,ch,cols,per_atlas,cells,atlases,atlas_rt[2];bool compact,ready;
 struct {const void *system;int row;unsigned used;bool cover,tinted,logo;u8 game_logo;}cell[MAX_CELLS];
 struct {unsigned frame,layout;int row,n,indices[ROOM_BOXES],target_n,target[ROOM_BOXES],tested;bool valid;}visible;
} shelf_scene_state;
static const shelf_box *held;
static unsigned bakes,analyses;static u64 clock_tick;
static bool available=true;
static u64 svcGetSystemTick(void){return ++clock_tick;}
static unsigned deficit_logs;
static void log_printf(const char *fmt,...){
 if(!strncmp(fmt,"shelf: cells=",13)) {
  va_list a;va_start(a,fmt);(void)va_arg(a,int);int visible=va_arg(a,int);(void)va_arg(a,int);va_end(a);
  assert(visible==(shelf_scene_view->zoom>.3f?shelf_scene_state.visible.n:0));
 }
 if(!strncmp(fmt,"shelf: missing",14))deficit_logs++;
}
static bool room_on=true;static bool in_room(void){return room_on;}
static bool room_look=true;static bool theme_is_room(void){return room_look;}
/* shelf_scene_live (shelf_scene.c): the harness makes the scene's parts and seeds its camera itself */
static bool shelf_scene_live(void){return shelf_scene_view && room_on && room_look;}
int shelf_frame_cells(int boxes,float thinnest,float cubby,int most);   /* the production rule (app/ui/shelf_frame.c) */
static int shelf_scene_cells_needed(const shelf_row *r){room_case_geo g;float thinnest=0;for(int i=0;i<r->n;i++)if(!i||r->box[i].t<thinnest)thinnest=r->box[i].t;
 return shelf_frame_cells(r->n,thinnest,room_case_section(room_scene_file(),0,&g)?g.inner:0,ROOM_BOXES+2);}

static const shelf_box *shelf_scene_pulled(const void *v){(void)v;return held;}
static C3D_Tex *covers_small(int c,Tex3DS_SubTexture *s){static C3D_Tex t;(void)c;(void)s;return available?&t:NULL;}
static void average_color(shelf_box *b,C3D_Tex *t,Tex3DS_SubTexture *s){(void)t;(void)s;analyses++;b->color=1;}
/* A system logo: decoded in memory, or its file still to be read from the card (covers_logo_due). */
static bool mark_decoded,mark_due;static unsigned mark_asks;
static void *logo_of(const void *s){static int l;(void)s;mark_asks++;return mark_decoded?&l:NULL;}
static bool covers_logo_due(const void *s){(void)s;return !mark_decoded && mark_due;}
static const void *shelf_scene_room;
static void covers_pump(void){}
static int theme(void){return 0;}
static const void *theme_room(int t){(void)t;return NULL;}
static void shelf_scene_frame(const void *v){(void)v;}
static void video_gpu_frame_begin(void){}
static void video_gpu_wait_previous(void){}
static void pre_draw(void){}
static void video_hold(void){}
static bool small_covers_read=true;
static int small_known;   /* -1 not read, 0 none, 1 it has one */
static int covers_small_known(int game){(void)game;return small_covers_read?small_known:-1;}
static bool covers_cached_art_ready(void){return small_covers_read;}
static bool covers_small_settled(int game){(void)game;return small_covers_read;}
static bool covers_return_waits(void){return false;}
static void covers_return_offered(void){}
bool shelf_scene_mark_final(const shelf_box *b,int cell);
'''
art_end=sp.index('} spine_art;')+len('} spine_art;')
prefix+=sp[sp.rindex('typedef struct {',0,art_end):art_end]
prefix+=r'''
static const shelf_box *logo_box;
static bool logo_lowres;
static bool spine_art_get(const shelf_box *b,int rank,spine_art *art)
{
 static C3D_Tex logo;
 (void)rank;
 if(b==logo_box)*art=(spine_art){.tex=&logo,.lowres=logo_lowres};
 return true;
}
static void spine_offer(const shelf_box *b,int rank){(void)b;(void)rank;}
static bool covers_spine_held(void){return false;}   /* no drawing holds the logos' memory (tests/shelf/spine_finish.c) */
/* The card's game logo for a spine (covers_spine_due): 0 none coming, 1 still being read, 2 uploaded, 3 low-resolution. */
static int game_logo_due;
static bool covers_spine_kept_color(const char *key,unsigned *color,unsigned *accent,bool *nocover){(void)key;(void)color;(void)accent;(void)nocover;return false;}
static int spine_due(const shelf_box *b){return b==logo_box?game_logo_due:0;}
/* Its logo is on the card: learnt this session, or listed in the spine cache (covers_spine_on_card). */
static const shelf_box *card_box;
static bool spine_on_card(const shelf_box *b){return b->logo || b==card_box;}
static bool bake(shelf_box *b,int c,const spine_art *art){(void)b;(void)c;bakes++;return art->tex!=NULL;}
#define BAKE_SPINE bake   /* The scheduler uses the regular paint substitute in this fixture. */
static void C2D_SceneBegin(int n){(void)n;}
static void C3D_DepthTest(bool b,int a,int c){(void)b;(void)a;(void)c;}
static void C2D_Flush(void){}
'''
body=ns['body']
a=s.index('int shelf_scene_visible_spines(int r, int *indices, int cap)\n{');b=s.index('// the hands and the case',a)
body+=s[a:b]
body+=sp[sp.index('static int room_target_spines(int r,int *indices,int cap)\n{'):]
a=sp.index('int shelf_scene_active_row(void)');b=sp.index('static void cell_rect(',a)
body+=sp[a:b]
a=sp.index('static int cell_for(');b=sp.index('// A colour with its HSL',a)
body+=sp[a:b]
a=sp.index('static BB_MENU_CODE int add_spine_candidates(');b=sp.index('static int room_target_spines(',a)
body+=sp[a:b].replace('BB_MENU_CODE ', '')
a=sp.index('// The cell carries its system');b=sp.index('// the system\'s downloaded logo centred',a)
body+=sp[a:b].replace('BB_MENU_CODE ', '')
a=s.index('// What a visible spine still lacks');b=s.index('#ifdef BB_UI_FIXTURES',a)
body+=s[a:b].replace('BB_MENU_CODE ', '').replace('const shelf_view *v','const __typeof__(view) *v')
if "// A game starts: the open row's visible boxes" in body:   # the kept shelf's colour report runs at launch, not here
 k0=body.index("// A game starts: the open row's visible boxes");k1=body.index('// At the start of the next frame',k0)
 body=body[:k0]+body[k1:]
main=r'''
int main(int argc,char **argv){
 assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long size=ftell(f);rewind(f);
 void *data=malloc(size);assert(data && fread(data,1,size,f)==(size_t)size);fclose(f);char err[80];assert(room_parse(&file,data,size,err,sizeof(err)));
 shelf_box boxes[1024];shelf_row rows[3]={{0}};shelf_scene_view->rows=rows;shelf_scene_view->nrows=3;shelf_scene_view->level=SHELF_ONE;shelf_scene_view->row=0;
 const int counts[]={8,64,1024};
 for(int style=0;style<2;style++)for(unsigned ci=0;ci<3;ci++)
 for(int thick=0;thick<3;thick++)for(int stereo=0;stereo<2;stereo++)for(int end=0;end<2;end++){
  int count=counts[ci];float x=0,t=style?23:10.5f;
  for(int i=0;i<count;i++){float w=thick && i==count/2?(thick==1?80:300):t;boxes[i]=(shelf_box){.x=x+2+w/2,.t=w,.h=125,.w=142,.cover=i,.row=i,.system=&file,.title="fixture"};x+=w+2;}
  shelf_scene_view->layout++;rows[0]=(shelf_row){.n=count,.end=x,.hmax=125,.s=2,.box=boxes};
  room_section sec[3]={{0,count,t},{0,0,t},{0,0,t}};room_case_plan_make(&file,sec,3,&plan);
  shelf_scene_view->cur=shelf_scene_view->sel[0]=end?count-1:0;shelf_scene_view->zoom=1;ui_parallax=stereo?1.5f:0;
  float tx,base;assert(cam_target(0,&tx,&base));
  room_pose close=room_section_pose(&file,tx,base,125,0,0),wall=room_wall_pose(&file,plan.used,base);
  memset(&shelf_scene_state,0,sizeof(shelf_scene_state));shelf_scene_state.atlases=1;shelf_scene_state.cell_row=-1;shelf_scene_state.frame=1;cells_for(0);
  assert(shelf_scene_state.cells>=shelf_scene_cells_needed(&rows[0]) && shelf_scene_state.cells<=MAX_CELLS);
  // A full atlas of hidden items must not prevent visible admissions.
  for(int c=0;c<shelf_scene_state.cells;c++){shelf_scene_state.cell[c].used=1;shelf_scene_state.cell[c].system=&file;shelf_scene_state.cell[c].row=end?c:count-1-c;}
  // The wall preview can use spare cells. It must leave room for every
  // visible box in the destination even when the wall itself is crowded.
  shelf_scene_view->zoom=0;current_camera=wall;
  for(int frame=0;frame<200;frame++){shelf_scene_state.frame++;shelf_scene_bake_pending();}
  for(int j=0;j<shelf_scene_state.visible.target_n;j++)assert(shelf_scene_cell_of(&boxes[shelf_scene_state.visible.target[j]])>=0);
  assert(!deficit_logs);
  for(int frame=0;frame<150;frame++){
   float k=fminf(frame/60.0f,1);for(int j=0;j<9;j++)((float *)&current_camera)[j]=((float *)&wall)[j]*(1-k)+((float *)&close)[j]*k;
   shelf_scene_view->zoom=k;shelf_scene_state.frame++;analyses=0;shelf_scene_bake_pending();assert(analyses<=1);
   assert(shelf_scene_state.visible.tested<128);
   if(frame==0)assert(shelf_scene_state.visible.target_n>0); // destination warm-up starts on wall // culled index range, never projects all 1024 records
   int a[31],b[31];u64 before=clock_tick;
   int na=shelf_scene_visible_spines(0,a,31),nb=shelf_scene_visible_spines(0,b,31);
   assert(clock_tick==before && na==nb && !memcmp(a,b,na*sizeof(*a))); // both eyes reuse scheduler list
  }
  int visible[31],n=shelf_scene_visible_spines(0,visible,31);assert(n>0 && n<=31);
  for(int j=0;j<n;j++)assert(shelf_scene_cell_of(&boxes[visible[j]])>=0);
  unsigned settled=bakes;
  shelf_box alien={0};held=&alien;shelf_scene_state.frame++;shelf_scene_bake_pending();held=NULL; // foreign pointer never subtracted
  for(int frame=0;frame<90;frame++){shelf_scene_state.frame++;shelf_scene_bake_pending();}
  assert(bakes==settled); // complete coverage, no eviction/repaint churn
  // A held case outside the on-screen interval keeps its existing cell.
  held=&boxes[(int)shelf_scene_view->cur];int c=shelf_scene_cell_of(held);assert(c>=0);
  for(int frame=0;frame<50;frame++){shelf_scene_state.frame++;shelf_scene_bake_pending();assert(shelf_scene_cell_of(held)==c);}
  held=NULL;shelf_scene_state.frame++;shelf_scene_bake_pending();assert(shelf_scene_cell_of(&boxes[(int)shelf_scene_view->cur])>=0);
 }
 {
 // A legacy cache hit paints once and a full-resolution result replaces it once.
 logo_box=&boxes[shelf_scene_view->sel[0]];
 int logo_cell=shelf_scene_cell_of(logo_box);assert(logo_cell>=0);
 unsigned settled=bakes;
 logo_lowres=true;shelf_scene_state.frame++;shelf_scene_bake_pending();
 assert(shelf_scene_state.cell[logo_cell].game_logo==1 && bakes==settled+1);
 shelf_scene_state.frame++;shelf_scene_bake_pending();assert(bakes==settled+1);
 logo_lowres=false;shelf_scene_state.frame++;shelf_scene_bake_pending();
 assert(shelf_scene_state.cell[logo_cell].game_logo==2 && bakes==settled+2);
 shelf_scene_state.frame++;shelf_scene_bake_pending();assert(bakes==settled+2);
 logo_box=NULL;
 }
 // After a game the system logo was freed at launch: a covered return holds until every visible spine
 // is baked with the decoded logo, never with the name it falls back to meanwhile.
 shelf_scene_state.ready=true;
 int seen[31],seen_n=shelf_scene_visible_spines(0,seen,31);assert(seen_n>0);
 mark_due=true;mark_decoded=false;
 for(int j=0;j<seen_n;j++){int c=shelf_scene_cell_of(&boxes[seen[j]]);assert(c>=0);shelf_scene_state.cell[c].logo=false;}
 assert(!shelf_scene_prime(shelf_scene_view));   /* the name is on the spines: stay covered */
 unsigned asked=mark_asks;assert(!shelf_scene_prime(shelf_scene_view) && mark_asks>asked);   /* and the logo is asked for */
 mark_decoded=true;
 assert(!shelf_scene_prime(shelf_scene_view));   /* decoded, not baked yet */
 for(int frame=0;frame<seen_n+2;frame++){shelf_scene_state.frame++;shelf_scene_bake_pending();}
 assert(shelf_scene_prime(shelf_scene_view));   /* baked with the logo: reveal */
 {   /* the settled check outside a Room view (a list look, or before the Room's first frame): false, never a crash */
  assert(shelf_scene_settled(shelf_scene_view));
  room_on=false;assert(!shelf_scene_settled(shelf_scene_view));room_on=true;
  room_look=false;assert(!shelf_scene_settled(shelf_scene_view));room_look=true;   /* a list look: its stale Room view is not asked */
  __typeof__(shelf_scene_view) keep=shelf_scene_view;shelf_scene_view=NULL;assert(!shelf_scene_settled(keep));shelf_scene_view=keep;
 }
 // A box without a colour after a game, the small covers not read again yet: it waits for them, unless it is known
 // (kept through the game) to have no cover.
 {int c=shelf_scene_cell_of(&boxes[seen[0]]);u32 was=boxes[seen[0]].color;boxes[seen[0]].color=0;small_covers_read=false;
  assert(!shelf_scene_prime(shelf_scene_view));boxes[seen[0]].nocover=true;assert(shelf_scene_prime(shelf_scene_view));
  // "no cover" is stale once its small cover exists (made off screen): it waits for the colour
  small_covers_read=true;small_known=1;assert(!shelf_scene_prime(shelf_scene_view));small_known=0;small_covers_read=false;
  boxes[seen[0]].nocover=false;small_covers_read=true;
  // the bake learns it: the small covers are read and this game has none
  available=false;shelf_scene_state.frame++;shelf_scene_bake_pending();assert(boxes[seen[0]].nocover && !boxes[seen[0]].color);
  available=true;boxes[seen[0]].nocover=false;boxes[seen[0]].color=was;(void)c;}
 // A game logo still being read from the card holds the return; once uploaded, until its spine is baked with it.
 // A logo only a download could bring, or none at all, never holds it.
 {logo_box=&boxes[seen[0]];int c=shelf_scene_cell_of(logo_box);assert(c>=0);
  mark_decoded=true;mark_due=false;for(int j=0;j<seen_n;j++)shelf_scene_state.cell[shelf_scene_cell_of(&boxes[seen[j]])].logo=true;
  for(int frame=0;frame<seen_n+2;frame++){shelf_scene_state.frame++;shelf_scene_bake_pending();}
  assert(shelf_scene_prime(shelf_scene_view));
  assert(logo_box->logo);   /* learnt when its logo showed: kept through a game with the colours */
  shelf_scene_state.cell[c].game_logo=0;game_logo_due=1;
  assert(!shelf_scene_prime(shelf_scene_view));   /* on the card, not read yet: stay covered */
  /* A mixed shelf: a game whose logo was never seen on the card (no file, never fetched, none at the source) is
     never waited for, whatever the card read says. */
  ((shelf_box *)logo_box)->logo=false;assert(shelf_scene_prime(shelf_scene_view));
  /* The first return after boot (or a rescan): never drawn this session, but its file is listed on the card. */
  card_box=logo_box;assert(!shelf_scene_prime(shelf_scene_view));card_box=NULL;
  ((shelf_box *)logo_box)->logo=true;
  game_logo_due=2;assert(!shelf_scene_prime(shelf_scene_view));   /* uploaded, the spine still has the title */
  for(int frame=0;frame<seen_n+2;frame++){shelf_scene_state.frame++;shelf_scene_bake_pending();}
  assert(shelf_scene_state.cell[c].game_logo==2 && shelf_scene_prime(shelf_scene_view));   /* baked: reveal */
  shelf_scene_state.cell[c].game_logo=0;game_logo_due=0;assert(shelf_scene_prime(shelf_scene_view));   /* nothing on the card */
  game_logo_due=3;logo_lowres=true;assert(!shelf_scene_prime(shelf_scene_view));
  for(int frame=0;frame<seen_n+2;frame++){shelf_scene_state.frame++;shelf_scene_bake_pending();}
  assert(shelf_scene_state.cell[c].game_logo==1 && shelf_scene_prime(shelf_scene_view));   /* the low-resolution copy is final */
  game_logo_due=0;logo_lowres=false;logo_box=NULL;}
 // No logo file (never downloaded, offline): the name is final and nothing waits.
 mark_decoded=mark_due=false;
 for(int j=0;j<seen_n;j++)shelf_scene_state.cell[shelf_scene_cell_of(&boxes[seen[j]])].logo=false;
 assert(shelf_scene_prime(shelf_scene_view));
 free(data);puts("Spines: real clamped stereo visibility/cache, single-atlas thick-box capacity, glide, short/1024 rows, held/put-back, eviction, logo upgrades, covered return waits for system marks and cached game logos and no churn PASS");
}
'''
with tempfile.TemporaryDirectory() as td:
 p=Path(td);(p/'test.c').write_text(prefix+body+main)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-sign-compare','-fsanitize=address,undefined','-I'+str(root/'include/breadbox'),'-I'+str(root/'platform/3ds'),'-I'+str(root/'app/ui'),str(p/'test.c'),str(root/'app/ui/room_bbr.c'),str(root/'app/ui/shelf_frame.c'),'-lm','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test'),str(root/'assets/romfs/room/room.bbr')],check=True)
