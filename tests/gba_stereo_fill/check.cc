// Layered 3D hole fill: synthetic scenes with exact expected rows, run through the real renderer.
// No ROM, no game data. Row 8 is a probe row (scanned without history); rows near it follow a frame later.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <initializer_list>
#define GBA_STEREO_DEBUG
#define BB_GBA_HOLE_FILL_SWITCH
#define BB_GBA_HOLE_STATS
#include "../../gba-core/video.cc"
#ifdef HOLE_PRE_CUT     // regression runs against the head before the cut row existed
#define CUT_ROW() 0u
#else
#define CUT_ROW() ((unsigned)hole_fill.cut)
#endif
#ifdef HOLE_OLD_CODE   // regression runs against the reviewed head: a frame starts when the row number falls
static void hole_frame_start(void) { hole_fill.last_y=255; }
#endif
extern "C" {
void gba_journal_row(unsigned, int) {}
void reload_timing_info(void) {}
const GixFrame *gba_index_frame(void){return NULL;}
int gba_index_row(unsigned,const int*,int){return 0;}
unsigned gba_index_enabled,gba_journal_enabled;
void gba_index_raster(uint16_t*,uint16_t*,unsigned){}
u16 io_registers[512], oam_ram[512], palette_ram_converted[512];
u8 vram[96*1024];
u32 reg[64], skip_next_frame;
int sprite_limit=1;
}
static u16 left[240*160], right[240*160];
static const u16 BD=0x0042, SPRITE=0xf800;
static u16 pal(unsigned i) { return 0x2000+i*0x0101; }

static void clear(void) {
 memset(vram,0,sizeof(vram)); memset(oam_ram,0,sizeof(oam_ram)); memset(io_registers,0,sizeof(io_registers));
 for(int i=0;i<128;i++) oam_ram[i*4]=0x200;
 for(unsigned i=1;i<256;i++) palette_ram_converted[i]=pal(i);
 palette_ram_converted[0]=BD; palette_ram_converted[257]=SPRITE;
 reg[OAM_UPDATED]=1;
 memset(&hole_fill,0,sizeof(hole_fill));
}
// 4bpp tile t: columns 1..8 (P) or solid 9 (N); 8bpp tile t at +0x4000 (affine layers)
static void tile4(unsigned t,bool stripes) {
 for(unsigned r=0;r<8;r++) for(unsigned j=0;j<4;j++)
  vram[t*32+r*4+j]=stripes ? ((2*j+2)<<4)|(2*j+1) : 0x99;
}
static void tile8(unsigned t,bool stripes) {
 for(unsigned i=0;i<64;i++) vram[0x4000+t*64+i]=stripes?(i&7)+1:9;
}
static void map_text(unsigned screenbase,unsigned col0,unsigned col1,unsigned tile) {
 for(unsigned ty=0;ty<32;ty++) for(unsigned tx=col0;tx<col1;tx++)
  ((u16*)(vram+screenbase*0x800))[ty*32+tx]=tile;
}
static void map_text_rows(unsigned screenbase,unsigned col0,unsigned col1,unsigned tile,unsigned row0,unsigned row1) {
 for(unsigned ty=row0;ty<row1;ty++) for(unsigned tx=col0;tx<col1;tx++)
  ((u16*)(vram+screenbase*0x800))[ty*32+tx]=tile;
}
static void map_aff(unsigned screenbase,unsigned col0,unsigned col1,unsigned tile) {
 for(unsigned ty=0;ty<16;ty++) for(unsigned tx=col0;tx<col1;tx++) vram[screenbase*0x800+ty*16+tx]=tile;
}
static void depths(int d0,int d1,int d2,int d3,int dobj) {
 stereo_depth[0]=d0;stereo_depth[1]=d1;stereo_depth[2]=d2;stereo_depth[3]=d3;
 for(int i=4;i<8;i++) stereo_depth[i]=dobj;
 stereo_ramp=60;stereo_flat=false;stereo_hold=0;
}
static void row(unsigned y,u16 *l,u16 *r,bool fill) {
 gba_screen_pixels=l; stereo_right=r; stereo_strength=256;
 gba_stereo_hole_fill_off=!fill;
 affine_reference_x[0]=affine_reference_x[1]=0;
 affine_reference_y[0]=affine_reference_y[1]=y*256;
 write_ioreg(REG_VCOUNT,y); update_scanline();
}
// A text layer at sample position sx: stripe tile in columns 0..7 of a 256 px map.
static int far_text(int sx) { sx&=255; return sx<64 ? (int)pal((sx&7)+1) : -1; }
static u16 expected_tile(int x,int eye,int h) {   // first opaque tile: left eye looks left first, right eye right
 for(int k=1;k<=8;k++) for(int sg=0;sg<2;sg++) {
  int step=((sg==0)==(eye<0)?-k:k);
  int c=far_text(x-h*eye+step*8);
  if(c>=0) return (u16)c;
 }
 return 0;
}
static unsigned diff_count(const u16 *a,const u16 *b,unsigned y,unsigned *first,unsigned *last) {
 unsigned n=0; *first=240; *last=0;
 for(unsigned x=0;x<240;x++) if(a[y*240+x]!=b[y*240+x]) { n++; if(x<*first)*first=x; *last=x; }
 return n;
}
static u16 off_l[240*160], off_r[240*160];
static void no_sentinel(unsigned y) {
 for(unsigned x=0;x<240;x++) assert(left[y*240+x]!=HOLE_SENT && right[y*240+x]!=HOLE_SENT);
 assert(palette_ram_converted[0]==BD);
}

// Scene A rows (far stripes in columns 0..7, near block 8..15, 4 px per eye): the filled pixels are exactly the repeated
// tile in both eyes ([60,64) left, [0,4) right), every other pixel is what the fill-off render draws.
static void scene_a_row(unsigned y,bool filled) {
 row(y,off_l,off_r,false);
 for(unsigned x=0;x<240;x++) {
  bool hl=filled&&x>=60&&x<64, hr=filled&&x<4;
  assert(left[y*240+x]==(hl?expected_tile(x,-1,4):off_l[y*240+x]));
  assert(right[y*240+x]==(hr?expected_tile(x,1,4):off_r[y*240+x]));
 }
}
static void scene_a(unsigned far_row0,unsigned far_row1) {
 clear(); tile4(1,true); tile4(2,false); map_text_rows(1,0,8,1,far_row0,far_row1); map_text(2,8,16,2);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
}
// Fill only changes backdrop-coloured pixels; true when row y differs from the fill-off render.
static bool row_filled(unsigned y) {
 row(y,off_l,off_r,false);
 bool d=false;
 for(unsigned x=0;x<240;x++) {
  if(left[y*240+x]!=off_l[y*240+x]) { d=true; assert(off_l[y*240+x]==BD); }
  if(right[y*240+x]!=off_r[y*240+x]) { d=true; assert(off_r[y*240+x]==BD); }
 }
 return d;
}

static void scen1(void) {
 unsigned f,l; (void)f; (void)l;
 // Mode 1: affine far layer, text layer near it (a HUD): the near layer never fills a hole of the far one.
 clear(); tile8(1,true); map_aff(4,0,8,1); tile4(2,false); map_text(2,8,16,2);
 write_ioreg(REG_BGxCNT(2),(4<<8)|(1<<2)|1); write_ioreg(REG_BGxCNT(0),(2<<8)|0);
 write_ioreg(REG_BGxPA(2),256);write_ioreg(REG_BGxPD(2),256);
 write_ioreg(REG_DISPCNT,0x0501);
 depths(0,0,2048,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(diff_count(off_l,left,8,&f,&l)==4 && f==60 && l==63);
 for(unsigned x=60;x<64;x++) assert(left[8*240+x]==pal(8));    // the neighbor, not the HUD's solid tile (pal 9)
 assert(diff_count(off_r,right,8,&f,&l)==4 && f==0 && l==3);
 for(unsigned x=0;x<4;x++) assert(right[8*240+x]==pal(1));     // the neighbor in the right eye too
 assert(hole_fill.renders==0);
 for(unsigned x=0;x<240;x++) { if(x<60||x>63) assert(left[8*240+x]==off_l[8*240+x]); if(x>3) assert(right[8*240+x]==off_r[8*240+x]); }
}
static void scen2(void) {
 unsigned f,l; (void)f; (void)l;
 // A drawn pixel of the backdrop's colour next to the hole (black outline on a black backdrop) does not hide the hole.
 clear(); tile4(1,true); tile4(2,false); tile4(3,true);
 for(unsigned r=0;r<8;r++) vram[1*32+r*4+3]=0x77;               // tile 1: stripe columns 6,7 both 7; tile 3 keeps column 7 = 8
 map_text(1,0,7,1); map_text(1,7,8,3); map_text(2,8,16,2);
 palette_ram_converted[8]=BD;                                  // the last stripe column is drawn in the backdrop's colour
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(diff_count(off_l,left,8,&f,&l)==4 && f==60 && l==63);
 for(unsigned x=60;x<64;x++) assert(left[8*240+x]==pal(((x+4-8)&7)+1));
 for(unsigned x=0;x<4;x++) assert(right[8*240+x]==palette_ram_converted[x==3?7:((x+4)&7)+1]);   // right eye: stripe columns 4..7 (tile 1 column 7 is 7)
 for(unsigned x=0;x<240;x++) { if(x<60||x>63) assert(left[8*240+x]==off_l[8*240+x]); if(x>3) assert(right[8*240+x]==off_r[8*240+x]); }
}
static void scen3(void) {
 unsigned f,l; (void)f; (void)l;
 // Wide runs of open backdrop do not use up the runs a row may look at: the hole after three of them is filled.
 clear(); tile4(1,true); tile4(2,false); map_text(1,7,8,1); map_text(2,8,16,2);   // far: one tile, x 56..63
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x1300);
 memset(vram+0x10000,0x11,32);
 for(unsigned i=0;i<3;i++) { oam_ram[i*4]=4; oam_ram[i*4+1]=9+17*i; oam_ram[i*4+2]=0; }   // sprites at 9, 26, 43: gaps of 9
 depths(2048,0,0,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(diff_count(off_l,left,8,&f,&l)==4 && f==60 && l==63);
 for(unsigned x=60;x<64;x++) assert(left[8*240+x]==pal(((x+4-8)&7)+1));
 assert(!memcmp(off_r+8*240,right+8*240,480));                 // right eye: its open run is too wide to be a hole
 for(unsigned x=0;x<240;x++) if(x<60||x>63) assert(left[8*240+x]==off_l[8*240+x]);
}
static void scen4(void) {
 unsigned f,l; (void)f; (void)l;
 // Holes only in the last rows: the scene cut covers them (row 159 is a probe row in the first frame).
 clear(); tile4(1,true); tile4(2,false); map_text_rows(1,0,8,1,19,20); map_text(2,8,16,2);   // far layer only in y 152..159
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 for(int frame=0;frame<2;frame++) { hole_frame_start(); for(unsigned y=1;y<160;y++) row(y,left,right,true); }
 for(unsigned y=1;y<160;y++) scene_a_row(y,y>=152);            // exact in both eyes; rows without the far layer are as before
}
static void scen5(void) {
 unsigned f,l; (void)f; (void)l;
 // The per-frame limit is real: layer renders stop near HOLE_FRAME_WORK, rows after it are as before.
 clear(); tile4(1,true); tile4(2,false);
 for(unsigned g=0;g<8;g++) { map_text(1,g*4,g*4+2,1); map_text(2,g*4+2,g*4+4,2); }
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 for(int frame=0;frame<3;frame++) {
  hole_frame_start();
  for(unsigned y=1;y<160;y++) row(y,left,right,true);
  if(!frame) assert(hole_fill.work>=HOLE_FRAME_WORK && hole_fill.work<=HOLE_FRAME_WORK+40);   // the first frame stops at the limit
 }
 unsigned first_open=0;                                      // the rows from the cut down are the fill-off picture, those above only differ at backdrop pixels
 for(unsigned y=1;y<160;y++) { bool d=row_filled(y); if(!d && !first_open) first_open=y; if(first_open) assert(!d); }
 assert(first_open>8 && first_open<160);
 #ifndef HOLE_PRE_CUT
 assert(CUT_ROW() && first_open>=CUT_ROW() && first_open<=CUT_ROW()+1u);
 #endif
}
// A scene that needs a little more than the limit in every other frame: the same rows are filled frame after frame.
static void scen6(void) {
 bool prev[160]={false}; unsigned sets_changed=0;
 for(unsigned frame=0;frame<10;frame++) {
  if(!frame) {
   clear(); tile4(1,true); tile4(2,false);
   write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
   depths(2048,0,0,0,0);
  }
  memset(vram+0x800,0,0x1000);
  // four holes a row and eye, tile rows 0..16: a little over the limit. Every other frame the first one is not there:
  // a quarter less work, the same rows still have holes (so the same rows are filled).
  for(unsigned g=(frame&1)?1:0;g<4;g++) { map_text_rows(1,g*4,g*4+2,1,0,17); map_text_rows(2,g*4+2,g*4+4,2,0,17); }
  hole_frame_start();
  for(unsigned y=1;y<160;y++) row(y,left,right,true);
  bool now[160];
  for(unsigned y=1;y<160;y++) now[y]=row_filled(y);
  if(frame>=3) for(unsigned y=1;y<160;y++) sets_changed+=now[y]!=prev[y];
  memcpy(prev,now,sizeof(prev));
 }
 assert(!sets_changed);
 #ifndef HOLE_PRE_CUT
 assert(CUT_ROW() && CUT_ROW()<136 && prev[1]);               // it did hit the limit, and the same rows above the cut stayed filled
 #endif
}
// A new frame starts at row 0, also when the last frame stopped early and this one's first row is further down.
static void scen7(void) {
 scene_a(0,32);
 hole_frame_start();
 for(unsigned y=1;y<40;y++) row(y,left,right,true);
 hole_fill.work=HOLE_FRAME_WORK+1;                           // that frame ended at the limit
 depths(0,0,0,0,0);
 for(unsigned y=0;y<40;y++) row(y,left,right,true);          // next frame: no disparity until row 40 (row 0 starts the frame)
 depths(2048,0,0,0,0);
 row(40,left,right,true);
 scene_a_row(40,true);
}
// A layer's tile search that misses on the empty rows at the top is tried again further down.
static void scen8(void) {
 clear(); tile4(1,true); tile4(2,false);
 for(unsigned i=0;i<32;i++) vram[3*32+i]=0xBB;               // tile 3: solid colour 11
 map_text(1,0,8,1); map_text(2,8,16,2); map_text_rows(3,0,4,3,4,32);   // the layer behind has tiles from row 32 down
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_BGxCNT(2),(3<<8)|2); write_ioreg(REG_DISPCNT,0x0700);
 depths(2048,0,3072,0,0);
 for(unsigned y=1;y<48;y++) row(y,left,right,true);
 row(40,off_l,off_r,false);
 for(unsigned x=60;x<64;x++) assert(left[40*240+x]==pal(11));  // the layer behind fills (its tile 5 steps left)
 for(unsigned x=0;x<4;x++) assert(right[40*240+x]==pal(11));
 for(unsigned x=0;x<240;x++) { if(x<60||x>63) assert(left[40*240+x]==off_l[40*240+x]); if(x>3) assert(right[40*240+x]==off_r[40*240+x]); }
}
static void scen9(void) {
 // The short-span reader must match the compositor across flips, palette
 // banks, both tile formats, and map blocks, including a wrap at x=0.
 clear();
 constexpr unsigned map_base=16;
 unsigned random=43217;
 for(unsigned i=0;i<256*64;i++) {
  random=random*1664525u+1013904223u;
  vram[i]=(random>>26)&15;
 }
 auto *map=reinterpret_cast<u16 *>(vram+map_base*2048);
 for(unsigned cell=0;cell<4096;cell++)
  map[cell]=(cell&255)|((cell/13)%64<<10);
 for(unsigned size=0;size<4;size++) for(unsigned bpp=0;bpp<2;bpp++) {
  write_ioreg(REG_BGxCNT(0),(size<<14)|(map_base<<8)|(bpp<<7));
  for(unsigned y: {8u,149u}) {
   write_ioreg(REG_VCOUNT,y);
   write_ioreg(REG_BGxVOFS(0),225);
   for(unsigned scroll: {0u,249u,252u,255u,499u,509u}) {
    const HoleTextRow text=hole_text_row(0,y,scroll);
    for(int shift=-4;shift<=4;shift++) for(unsigned start: {0u,3u,7u,60u,232u}) {
     unsigned end=start+8;
     u16 reference[240], decoded[240];
     for(unsigned x=start;x<end;x++) reference[x]=decoded[x]=HOLE_SENT;
     write_ioreg(REG_BGxHOFS(0),(scroll+shift)&511);
     render_scanline_text<u16,FULLCOLOR,false>(0,start,end,reference,palette_ram_converted);
     hole_text_pixels(text,shift,start,end,255,decoded);
     for(unsigned x=start;x<end;x++) assert(decoded[x]==reference[x]);
     u32 covered=0;
     for(unsigned x=start;x<end;x++) covered|=(u32)(reference[x]!=HOLE_SENT)<<(x-start);
     assert(hole_text_coverage(text,shift,start,end)==covered);
    }
   }
  }
 }
}
static void map_pair_rules(void) {
 clear();
 stereo_ramp=60;
 write_ioreg(REG_DISPCNT,0x0c00);
 stereo_depth[2]=0; stereo_depth[3]=8*256;
 stereo_map_depth(); stereo_map_depth();
 assert(!hole_fill.map_pairs && stereo_depth[3]==8*256);
 write_ioreg(REG_BG2VOFS,40); write_ioreg(REG_BG3VOFS,40);
 stereo_map_depth();
 assert(hole_fill.map_pairs && stereo_depth[3]==8*256);
 video_reset_map_pairs();  // same reset as reload_state_timing
 stereo_map_depth();
 assert(stereo_depth[3]==8*256);
 stereo_map_depth();
 assert(stereo_depth[3]==0);
 stereo_depth[3]=8*256;
 write_ioreg(REG_BLDCNT,0x44);
 stereo_map_depth(); stereo_map_depth();
 assert(!hole_fill.map_pairs && stereo_depth[3]==8*256);
}

// A floor with an opaque placeholder hidden under a cabinet. The window
// covers the screen, and the actor stands at priority 2 above the floor.
static void map_frame(bool together) {
 clear();
 gba_stereo_config(NULL,0);
 gba_stereo_config(right,256);
 tile4(1,true); tile4(2,false); tile4(3,false);
 map_text(30,0,32,1);
 map_text(30,10,12,0x3002);
 map_text(28,10,12,3);
 palette_ram_converted[0x39]=0xf81f;
 for(unsigned i=0;i<4;i++) {
  const unsigned blocks[]={31,29,28,30};
  write_ioreg(REG_BGxCNT(i),(blocks[i]<<8)|i);
  write_ioreg(REG_BGxVOFS(i),i?40:0);
 }
 write_ioreg(REG_BG3HOFS,together?0:8);
 write_ioreg(REG_DISPCNT,0x7f60);
 write_ioreg(REG_WIN0H,240); write_ioreg(REG_WIN0V,160);
 write_ioreg(REG_WININ,0x1f1f); write_ioreg(REG_WINOUT,0x0101);
 memset(vram+0x10000,0x11,32);
 oam_ram[0]=4; oam_ram[1]=120; oam_ram[2]=2<<10;
 if(together) { // Reflection drawn over BG3, behind the priority-2 actor.
  oam_ram[4]=4; oam_ram[5]=144; oam_ram[6]=3<<10;
 }
 for(int frame=0;frame<90;frame++)
  for(unsigned y=0;y<16;y++) row(y,left,right,true);
 for(int eye=-1;eye<=1;eye+=2) {
  const u16 *p=(eye<0?left:right)+8*240;
  for(int x=0;x<240;x++) {
   int sx=(x+(together?0:8-4*eye))&255;
   u16 expected=x>=80 && x<96 ? pal(9) :
     x>=120-eye && x<128-eye ? SPRITE :
     together && x>=144-eye && x<152-eye ? SPRITE :
     sx>=80 && sx<96 ? 0xf81f : pal(1+(sx&7));
   assert(p[x]==expected);
  }
 }
 if(together) {
  // A brief disagreement must not move the floor.
  write_ioreg(REG_BG3VOFS,41);
  for(int frame=0;frame<3;frame++) {
   row(0,left,right,true);
   assert(stereo_half[3]==0);
  }
 }
 gba_stereo_config(NULL,0);
}
int main(int argc,char **argv) {
 if(argc>1) { switch(atoi(argv[1])) { case 1: scen1(); break; case 2: scen2(); break; case 3: scen3(); break; case 4: scen4(); break; case 6: scen6(); break; case 7: scen7(); break; case 8: scen8(); break; default: scen5(); } puts("scenario PASS"); return 0; }
 map_pair_rules();
 map_frame(false);
 map_frame(true);
 // Scene A: far stripe layer BG0 (4 px per eye behind), near solid block BG1 at screen.
 // Left eye: far moves left 4 and leaves [60,64) open. Right eye: far moves right 4: its map has nothing left of x=0.
 clear(); tile4(1,true); tile4(2,false); map_text(1,0,8,1); map_text(2,8,16,2);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 unsigned f,l;
 assert(diff_count(off_l,left,8,&f,&l)==4 && f==60 && l==63);
 for(unsigned x=60;x<64;x++) {
  assert(off_l[8*240+x]==BD);                           // trunk: the backdrop shows
  assert(left[8*240+x]==expected_tile(x,-1,4));          // repeated tile, exact
 }
 assert(left[8*240+60]==pal(1) && left[8*240+63]==pal(4));   // sx = x+4-8: stripe columns 0..3
 assert(diff_count(off_r,right,8,&f,&l)==4 && f==0 && l==3);  // the left screen edge in the right eye
 for(unsigned x=0;x<4;x++) { assert(off_r[8*240+x]==BD); assert(right[8*240+x]==expected_tile(x,1,4)); }
 assert(right[8*240+0]==pal(5));                              // sx = x-4+8: stripe columns 4..7
 no_sentinel(8);
 // Rows away from a probe row and not near a hole last frame are rendered exactly as before.
 clear(); tile4(1,true); tile4(2,false); map_text(1,0,8,1); map_text(2,8,16,2);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 row(3,off_l,off_r,false); row(3,left,right,true);
 assert(!memcmp(off_l+3*240,left+3*240,480) && !memcmp(off_r+3*240,right+3*240,480) && !hole_fill.scanned);
 // Row history and scene cut. Frame 1 has no history: only the probe rows are looked at until the first hole is found
 // (row 7: the probe offset is 1 in the first frame); from there every row is, and so is every row of frame 2.
 // Rows before the first hole stay as before for that one frame.
 hole_frame_start(); memset(&hole_fill.scanned,0,sizeof(u32)*6);
 for(unsigned y=1;y<32;y++) row(y,left,right,true);
 assert(hole_fill.scanned==25u && hole_fill.runs==25u*2u);   // rows 7..31; the hole in each eye (the open backdrop is too wide to be one)
 for(unsigned y=1;y<32;y++) scene_a_row(y,y>=7);
 hole_frame_start(); memset(&hole_fill.scanned,0,sizeof(u32)*6);
 for(unsigned y=1;y<32;y++) row(y,left,right,true);
 assert(hole_fill.scanned==31u);                              // the whole picture once
 for(unsigned y=1;y<32;y++) scene_a_row(y,true);
 // Then only rows near last frame's holes (and the probe rows).
 clear(); tile4(1,true); tile4(2,false); map_text_rows(1,0,8,1,2,3); map_text(2,8,16,2);   // far layer only in tile row 2 (y 16..23)
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 for(int frame=0;frame<3;frame++) { hole_frame_start(); memset(&hole_fill.scanned,0,sizeof(u32)*6); for(unsigned y=1;y<48;y++) row(y,left,right,true); }
 for(unsigned y=1;y<48;y++) scene_a_row(y,y>=16&&y<24);      // the holes are filled, exact in both eyes
 assert(hole_fill.scanned==20u);                              // rows 12..27 and the probe rows 5, 29, 37, 45
 scen4();
 // A hole 8 rows tall is found by a probe row in the first frame and filled whole in the second.
 clear(); tile4(1,true); tile4(2,false); map_text_rows(1,0,8,1,5,6); map_text(2,8,16,2);   // far layer only in y 40..47: 8 rows
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 for(int frame=0;frame<2;frame++) { hole_frame_start(); for(unsigned y=1;y<160;y++) row(y,left,right,true); }
 for(unsigned y=1;y<160;y++) scene_a_row(y,y>=40&&y<48);
 // No hole anywhere (the far layer covers everything): rows are scanned only at probes and cost no render.
 clear(); tile4(1,true); tile4(2,false); map_text(1,0,32,1); map_text(2,8,16,2);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 for(unsigned y=1;y<32;y++) row(y,left,right,true);
 assert(!hole_fill.runs && !hole_fill.windows && !hole_fill.renders && !hole_fill.tile_px && !hole_fill.smear_px);
 // Same scene with the depths equal: nothing can open, nothing is scanned.
 depths(0,0,0,0,0); memset(&hole_fill.scanned,0,sizeof(u32)*6);
 for(unsigned y=1;y<32;y++) row(y,left,right,true);
 assert(!hole_fill.scanned);

 // Fallback: both layers affine (no tile to repeat): the nearest drawn pixel on the far side is copied.
 clear(); tile8(1,true); tile8(2,false); map_aff(5,0,8,1); map_aff(4,8,16,2);
 write_ioreg(REG_BGxCNT(2),(4<<8)|(1<<2)|0); write_ioreg(REG_BGxCNT(3),(5<<8)|(1<<2)|1);
 write_ioreg(REG_BGxPA(2),256);write_ioreg(REG_BGxPD(2),256);write_ioreg(REG_BGxPA(3),256);write_ioreg(REG_BGxPD(3),256);
 write_ioreg(REG_DISPCNT,0x0C02);
 depths(0,0,0,2048,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(diff_count(off_l,left,8,&f,&l)==4 && f==60 && l==63);
 for(unsigned x=60;x<64;x++) assert(left[8*240+x]==left[8*240+59]);
 assert(left[8*240+59]==pal(8));
 assert(diff_count(off_r,right,8,&f,&l)==4 && f==0 && l==3);
 for(unsigned x=0;x<4;x++) assert(right[8*240+x]==right[8*240+4]);
 assert(hole_fill.renders==0);                              // no text layer: no tile search at all
 no_sentinel(8);

 // A sprite in front of the hole keeps its pixels; the rest of the hole is filled.
 clear(); tile4(1,true); tile4(2,false); map_text(1,0,8,1); map_text(2,8,16,2);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x1300);
 memset(vram+0x10000,0x11,32); oam_ram[0]=4; oam_ram[1]=62; oam_ram[2]=0;   // 8x8 at (62,4), priority 0
 depths(2048,0,0,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(left[8*240+62]==SPRITE && left[8*240+63]==SPRITE);
 assert(left[8*240+60]==expected_tile(60,-1,4) && left[8*240+61]==expected_tile(61,-1,4));
 assert(diff_count(off_l,left,8,&f,&l)==2 && f==60 && l==61);
 no_sentinel(8);

 // Rows the fill does not handle (a window, a faded backdrop, active mosaic) are exactly as before; every other row,
 // blends and brightness included, changes only at the hole pixels, and no hole pixel keeps the backdrop.
 struct Variant { const char *name; unsigned dispcnt, bldcnt, bldy, mosaic, bg0cnt; bool as_before; int expect; };
 const Variant variants[]={
  {"window",        0x3300,0x0000,0,0x0000,0,true, 0},
  {"faded backdrop",0x1300,0x00bf,8,0x0000,0,true, 0},
  {"mosaic",        0x1300,0x0000,0,0x0011,0x40,true,0},
  {"alpha, backdrop second target",0x1300,0x2042,0,0x0000,0,false,-1},   // far layer is not a first target: exact tile
  {"alpha, far layer first target", 0x1300,0x0241,0,0x0000,0,false,-2},   // far layer skipped, a nearer layer never fills: the neighbor
  {"brightness, backdrop untouched",0x1300,0x0081,8,0x0000,0,false,-2},
  {"sprite mosaic", 0x1300,0x0000,0,0x0100,0,true, 0},
  {"mosaic bit, size 0",0x1300,0x0000,0,0x0000,0x40,false,-1},
 };
 for(const Variant &v:variants) {
  clear(); tile4(1,true); tile4(2,false); map_text(1,0,8,1); map_text(2,8,16,2);
  write_ioreg(REG_BGxCNT(0),(1<<8)|1|v.bg0cnt); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,v.dispcnt);
  write_ioreg(REG_WIN0H,240);write_ioreg(REG_WIN0V,160);write_ioreg(REG_WININ,0x3f);write_ioreg(REG_WINOUT,0x3f);
  write_ioreg(REG_BLDCNT,v.bldcnt);write_ioreg(REG_BLDALPHA,0x0808);write_ioreg(REG_BLDY,v.bldy);write_ioreg(REG_MOSAIC,v.mosaic);
  memset(vram+0x10000,0x11,32);
  depths(2048,0,0,0,0);
  row(8,off_l,off_r,false); row(8,left,right,true);
  if(v.as_before) {
   assert(!memcmp(off_l+8*240,left+8*240,480) && !memcmp(off_r+8*240,right+8*240,480) && !hole_fill.scanned);
   continue;
  }
  for(unsigned x=0;x<240;x++) {
   bool hole_l=x>=60&&x<64, hole_r=x<4;
   if(!hole_l) assert(left[8*240+x]==off_l[8*240+x]);
   if(!hole_r) assert(right[8*240+x]==off_r[8*240+x]);
  }
  for(unsigned x=60;x<64;x++) { assert(left[8*240+x]!=off_l[8*240+x]); assert(left[8*240+x]==(v.expect==-1?expected_tile(x,-1,4):left[8*240+59])); }
  for(unsigned x=0;x<4;x++) { assert(right[8*240+x]!=off_r[8*240+x]); assert(right[8*240+x]==(v.expect==-1?expected_tile(x,1,4):right[8*240+4])); }
  no_sentinel(8);
 }
 // A layer's own trailing edge next to plain backdrop is not a hole between drawn areas: text and logos do not grow.
 clear(); tile4(1,true); tile4(2,false);
 for(unsigned col=0;col<30;col+=2) map_text(1,col,col+1,1);   // stripes with a tile of backdrop between each
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(!memcmp(off_l+8*240,left+8*240,480));                 // left eye: every gap is next to plain backdrop
 assert(!memcmp(off_r+8*240+4,right+8*240+4,472));            // right eye: only the gap against the screen edge is a hole
 assert(diff_count(off_r,right,8,&f,&l)==4 && f==0 && l==3);
 // The right edge of the screen in the left eye: the far layer's map ends at column 29, so 4 px open at x=236.
 clear(); tile4(1,true); tile4(2,false); map_text(1,0,30,1);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(diff_count(off_l,left,8,&f,&l)==4 && f==236 && l==239);
 for(unsigned x=236;x<240;x++) {   // sx = x+4-8k with a tile every column: one step left
  assert(off_l[8*240+x]==BD);
  assert(left[8*240+x]==pal(((x+4-8)&7)+1));
 }
 // One moved layer alone (equal depth everywhere): the screen edges still open in both eyes and are filled.
 clear(); tile4(1,true); tile4(2,false); map_text(1,0,30,1);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_DISPCNT,0x0100);
 depths(2048,0,0,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(diff_count(off_l,left,8,&f,&l)==4 && f==236 && l==239);
 assert(diff_count(off_r,right,8,&f,&l)==4 && f==0 && l==3);
 no_sentinel(8);
 // A real palette entry can have the backdrop's RGB565 value.
 // Only an empty top index marks the column for the stereo fill.
 {
  u32 pixels[240];
  u16 normal[240], stereo[240];
  palette_ram_converted[3]=palette_ram_converted[0];
  for(auto &pixel:pixels) pixel=3;
  assert(stereo_blend_row(stereo,pixels,0,240)==0);
  pixels[0]=0;
  pixels[239]=0;
  merge_blend<BLEND_ONLY,true>(0,240,normal,pixels);
  assert(stereo_blend_row(stereo,pixels,0,240)==(1u|(1u<<29)));
  assert(!memcmp(normal,stereo,sizeof(normal)));
 }
 // Dither (a gap every second pixel): at most HOLE_ROW_RUNS runs a row and eye are looked at, the picture is as before.
 clear(); for(unsigned r=0;r<8;r++) for(unsigned j=0;j<4;j++) vram[3*32+r*4+j]=0x01;
 map_text(1,0,30,3);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 for(unsigned y=1;y<32;y++) { row(y,off_l,off_r,false); row(y,left,right,true); }
 assert(hole_fill.runs<=hole_fill.scanned*2*HOLE_ROW_RUNS && hole_fill.windows<=hole_fill.scanned*2*HOLE_ROW_RUNS*4);
 assert(hole_fill.work<=HOLE_FRAME_WORK+64);
 scen1();
 scen2();
 scen3();
 scen5();
 scen6();
 scen7();
 scen8();
  scen9();
 // Slider 0 / mono: no stereo at all, bit-identical rows with the fill on or off, and the backdrop entry is intact.
 clear(); tile4(1,true); tile4(2,false); map_text(1,0,8,1); map_text(2,8,16,2);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 gba_stereo_config(NULL,0);
 gba_screen_pixels=off_l; gba_stereo_hole_fill_off=1; write_ioreg(REG_VCOUNT,8); update_scanline();
 gba_screen_pixels=left; gba_stereo_hole_fill_off=0; write_ioreg(REG_VCOUNT,8); update_scanline();
 assert(!memcmp(off_l+8*240,left+8*240,480) && palette_ram_converted[0]==BD);
 // Stereo on but every depth zero: the same.
 depths(0,0,0,0,0);
 row(8,off_l,off_r,false); row(8,left,right,true);
 assert(!memcmp(off_l+8*240,left+8*240,480) && !memcmp(off_r+8*240,right+8*240,480));
 assert(!memcmp(left+8*240,right+8*240,480));

 // Cost bounds on one hole row: a layer's search stops after 8 tiles each way, and a layer that found nothing is dropped.
 clear(); tile4(1,true); tile4(2,false); map_text(1,0,8,1); map_text(2,8,16,2);
 write_ioreg(REG_BGxCNT(0),(1<<8)|1); write_ioreg(REG_BGxCNT(1),(2<<8)|0); write_ioreg(REG_DISPCNT,0x0300);
 depths(2048,0,0,0,0);
 row(8,left,right,true);
 assert(hole_fill.renders<=2*2*16);   // <= 16 candidates per hole, eye and layer
 printf("GBA stereo hole fill: tile repeat exact (both eyes, screen edge), affine fallback, sprites, window/blend/brightness/mosaic/alpha rows as trunk, mono and flat identical, scan limits PASS\n");
 return 0;
}
