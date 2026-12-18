/* Production CPU renderer vs production immutable indexed lists. */
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include "../../gba-core/video.cc"
extern "C" {
#include "../../gba-core/indexed.c"
u16 io_registers[512],oam_ram[512],palette_ram[512],palette_ram_converted[512];
u8 vram[96*1024];u32 reg[64],skip_next_frame;int sprite_limit=1;
/* Production enables the damage journal together with the compositor. */
unsigned gba_journal_enabled=1,gba_journal_pending;
uint32_t gba_journal_vram[96],gba_journal_pal[16],gba_journal_oam[4],gba_journal_regs[3];
void gba_journal_row(unsigned row,int){gba_journal_pending=1;gba_index_damage(row);memset(gba_journal_vram,0,sizeof(gba_journal_vram));memset(gba_journal_pal,0,sizeof(gba_journal_pal));memset(gba_journal_oam,0,sizeof(gba_journal_oam));memset(gba_journal_regs,0,sizeof(gba_journal_regs));}
void reload_timing_info(void) {}   /* video_reload_counters rebuilds the wait states (gba_memory.c) */
}
static u16 cpu[38400],right[38400],expected[38400],er[38400];
static unsigned char raw4[GIX_SLOTS*32],raw8[GIX_SLOTS*64];

/* Route changes inside a frame: with the indexed route on (mode 1) a brightness effect that starts, changes or ends at some row sends the
 * frame to the direct renderer; the rows the indexed route had already taken are rebuilt from the latched per-row state. The finished
 * frame must equal the same register timeline drawn by the direct renderer alone, and the next frame (indexed again) must not be stale. */
struct Ev{unsigned row,reg,val;};
static void jbit(unsigned reg){gba_journal_regs[reg/32]|=1u<<(reg%32);}
static void scene_setup(unsigned variant){
 memset(io_registers,0,sizeof(io_registers));memset(vram,0,sizeof(vram));
 for(unsigned i=0;i<128;i++)oam_ram[i*4]=512;
 for(unsigned i=0;i<512;i++){unsigned c=(i*997+i*i*13)&32767;palette_ram[i]=c;palette_ram_converted[i]=((c&31)<<11)|((c>>5&31)<<6)|(c>>10&31);}
 palette_ram[0]=0x0010;palette_ram_converted[0]=((0x10&31)<<11)|((0x10>>5&31)<<6)|(0x10>>10&31);
 for(unsigned i=0;i<16384;i++)vram[i]=(i*73+i/17)&255;
 for(unsigned i=0;i<0x4000;i++)vram[0x10000+i]=(((i*29)&0xe)+1)|((((i*13)&0xe)+1)<<4);
 for(unsigned i=0;i<2048;i++)address16(vram,16384+i*2)=(i&255)|((i&3)<<10)|((i&15)<<12);
 if(variant==0){write_ioreg(REG_DISPCNT,0x1300);write_ioreg(REG_BG0CNT,8<<8);write_ioreg(REG_BG1CNT,(8<<8)|1);write_ioreg(REG_BG0HOFS,9);write_ioreg(REG_BG1HOFS,59);write_ioreg(REG_BG0VOFS,29);
  oam_ram[0]=23;oam_ram[1]=17|0x4000;oam_ram[2]=5;}
 if(variant==1)write_ioreg(REG_DISPCNT,0);                       // backdrop only
 if(variant==2){write_ioreg(REG_DISPCNT,0x7300);write_ioreg(REG_BG0CNT,8<<8);write_ioreg(REG_BG1CNT,(8<<8)|1);write_ioreg(REG_WIN0H,31<<8|190);write_ioreg(REG_WIN0V,10<<8|130);
  write_ioreg(REG_WININ,0x0020);write_ioreg(REG_WINOUT,0x3f);}  // window 0 holds no layers but allows effects
}
static void run_frame(unsigned mode,const std::vector<Ev>&events,u16 *out,bool first){
 gba_screen_pixels=out;
 if(first){reg[OAM_UPDATED]=1;gba_index_config(mode,raw4,raw8);memset(gba_journal_vram,255,sizeof(gba_journal_vram));memset(gba_journal_pal,255,sizeof(gba_journal_pal));memset(gba_journal_oam,255,sizeof(gba_journal_oam));memset(gba_journal_regs,255,sizeof(gba_journal_regs));}
 for(unsigned y=0;y<160;y++){
  write_ioreg(REG_VCOUNT,y);
  for(const Ev&e:events)if(e.row==y){write_ioreg(e.reg,e.val);jbit(e.reg);}
  update_scanline();
 }
}
static void transitions(){
 unsigned cases=0;
 for(unsigned variant=0;variant<3;variant++)for(unsigned dir=2;dir<4;dir++)for(unsigned kind=0;kind<6;kind++)for(unsigned row:{1u,80u,159u}){
  const unsigned fade=(dir<<6)|0x3f,alphaOn=0x0040|0x3f|0x3f00;
  std::vector<Ev> f1,f2;
  switch(kind){
   case 0:f1={{row,REG_BLDY,9},{row,REG_BLDCNT,fade}};break;                                               // fade starts at row
   case 1:f1={{0,REG_BLDCNT,0x2060},{0,REG_BLDALPHA,0},{0,REG_BLDY,1},{row,REG_BLDCNT,(dir<<6)|0x20}};break;   // alpha backdrop frame, fade from row (the reviewer's ROM)
   case 2:f1={{0,REG_BLDY,5},{0,REG_BLDCNT,alphaOn},{0,REG_BLDALPHA,0x0808},{row,REG_BLDCNT,fade}};break;     // alpha, then fade
   case 3:f1={{0,REG_BLDY,9},{0,REG_BLDCNT,fade},{row,REG_BLDCNT,0}};break;                                  // fade from the top, ends at row
   case 4:f1={{row/2,REG_BLDY,9},{row/2,REG_BLDCNT,fade},{row==1?159u:(row+160)/2,REG_BLDCNT,0},{row==1?159u:(row+160)/2,REG_BLDY,0}};break; // on and off again
   default:f1={{0,REG_BLDY,3},{0,REG_BLDCNT,fade},{row,REG_BLDY,12}};break;                                  // coefficient changes while on
  }
  // next frame: everything off, a palette entry and a tile change in VBlank
  f2={{0,REG_BLDCNT,0},{0,REG_BLDY,0},{0,REG_BLDALPHA,0}};
  static u16 d1[38400],d2[38400],i1[38400],i2[38400],expected2[38400];
  for(unsigned mode:{0u,1u}){
   scene_setup(variant);u16 *o1=mode?i1:d1,*o2=mode?i2:d2;
   run_frame(mode,f1,o1,true);
   palette_ram[3]^=0x5a5a;palette_ram_converted[3]=((palette_ram[3]&31)<<11)|((palette_ram[3]>>5&31)<<6)|(palette_ram[3]>>10&31);vram[32*5+3]^=0xff;vram[0x10000+32*5+4]^=0x77;
   memset(gba_journal_vram,0,sizeof(gba_journal_vram));memset(gba_journal_pal,0,sizeof(gba_journal_pal));memset(gba_journal_oam,0,sizeof(gba_journal_oam));memset(gba_journal_regs,0,sizeof(gba_journal_regs));
   gba_journal_vram[0]|=1u<<5;gba_journal_vram[64]|=1u<<5;gba_journal_pal[0]|=1u<<3;
   run_frame(mode,f2,o2,false);
   if(mode)gba_index_raster(expected2,NULL,160);
  }
  for(unsigned i=0;i<38400;i++){
   if(i1[i]!=d1[i]){fprintf(stderr,"transition v%u dir%u kind%u row%u: frame 1 pixel (%u,%u) indexed-route %04x direct %04x\n",variant,dir,kind,row,i%240,i/240,i1[i],d1[i]);assert(0);}
   if(expected2[i]!=d2[i]){fprintf(stderr,"transition v%u dir%u kind%u row%u: frame 2 pixel (%u,%u) compositor %04x direct %04x\n",variant,dir,kind,row,i%240,i/240,expected2[i],d2[i]);assert(0);}
  }
  cases++;
 }
 assert(cases==3*2*6*3);
}
int main(){
 unsigned brightness_frames=0;
 gba_screen_pixels=cpu;
 for(unsigned test=0;test<13+12288+256;test++){
  memset(io_registers,0,sizeof(io_registers));memset(vram,0,sizeof(vram));
  for(unsigned i=0;i<128;i++)oam_ram[i*4]=512;
  for(unsigned i=0;i<512;i++){unsigned c=(i*997+i*i*13)&32767;palette_ram[i]=c;palette_ram_converted[i]=((c&31)<<11)|((c>>5&31)<<6)|(c>>10&31);}
  for(unsigned i=0;i<16384;i++)vram[i]=(i*73+i/17)&255;
  for(unsigned i=0;i<0x4000;i++)vram[0x10000+i]=(((i*29)&0xe)+1)|((((i*13)&0xe)+1)<<4);   // visible OBJ tiles: both nibbles non-zero
  for(unsigned i=0;i<2048;i++)address16(vram,16384+i*2)=(i&255)|((i&3)<<10)|((i&15)<<12);
  write_ioreg(REG_DISPCNT,0x1300);write_ioreg(REG_BG0CNT,8<<8);write_ioreg(REG_BG1CNT,(8<<8)|1|(test&1?128:0));
  write_ioreg(REG_BG0HOFS,test*9);write_ioreg(REG_BG1HOFS,59);write_ioreg(REG_BG0VOFS,29);
  oam_ram[0]=23;oam_ram[1]=17|0x4000;oam_ram[2]=5;
  if(test&2){write_ioreg(REG_BLDCNT,0x3f00|0x3f|((test&1?3:2)<<6));write_ioreg(REG_BLDY,11);}
  if(test&4){write_ioreg(REG_DISPCNT,0x7300);write_ioreg(REG_WIN0H,31<<8|190);write_ioreg(REG_WIN0V,10<<8|130);write_ioreg(REG_WIN1H,170<<8|45);write_ioreg(REG_WIN1V,145<<8|20);write_ioreg(REG_WININ,0x3b35);write_ioreg(REG_WINOUT,0x2e);}
  if(test>=8){write_ioreg(REG_BLDCNT,0x3f00|0x3f|64);write_ioreg(REG_BLDALPHA,11|11<<8);oam_ram[0]|=1024;}
  if(test>=13+12288){ // alpha blending over regions with no layer: the backdrop has nothing below it, so nothing is blended there
   static const unsigned ctl[4]={0x20,0x00,0x3f,0x1f};unsigned k=test-13-12288;
   write_ioreg(REG_DISPCNT,0x7300);write_ioreg(REG_WIN0H,31<<8|190);write_ioreg(REG_WIN0V,10<<8|130);write_ioreg(REG_WIN1H,170<<8|45);write_ioreg(REG_WIN1V,145<<8|20);
   write_ioreg(REG_WININ,ctl[k&3]|ctl[k>>2&3]<<8);write_ioreg(REG_WINOUT,ctl[k>>4&3]);
   write_ioreg(REG_BLDCNT,0x40|(k>>6&1?0x3f:0x20)|(k>>7&1?0x3f00:0x2000));write_ioreg(REG_BLDALPHA,5|9<<8);
  } else
  if(test>=13){ // colour effects x window effect bits (backdrop-only regions included) x semitransparent sprite targets
   static const unsigned ctl[4]={0x20,0x00,0x3f,0x1f},firsts[6]={0x3f,0x20,0x10,0x01,0x11,0x21},evys[4]={1,5,16,31};unsigned k=test-13;
   write_ioreg(REG_DISPCNT,0x7300);write_ioreg(REG_WIN0H,31<<8|190);write_ioreg(REG_WIN0V,10<<8|130);write_ioreg(REG_WIN1H,170<<8|45);write_ioreg(REG_WIN1V,145<<8|20);
   write_ioreg(REG_WININ,ctl[k&3]|ctl[k>>2&3]<<8);write_ioreg(REG_WINOUT,ctl[k>>4&3]);
   unsigned semi=k>>9&3,fi=k>>11;write_ioreg(REG_BLDCNT,((k>>6&1?2:3)<<6)|firsts[fi]|(semi==2?0:0x3f00));write_ioreg(REG_BLDY,evys[k>>7&3]);write_ioreg(REG_BLDALPHA,11|11<<8);
   if(semi)oam_ram[0]|=1024;
  }
  reg[OAM_UPDATED]=1;gba_index_config(2,raw4,raw8);
  memset(gba_journal_vram,255,sizeof(gba_journal_vram));memset(gba_journal_pal,255,sizeof(gba_journal_pal));memset(gba_journal_oam,255,sizeof(gba_journal_oam));memset(gba_journal_regs,255,sizeof(gba_journal_regs));
  for(unsigned y=0;y<160;y++){write_ioreg(REG_VCOUNT,y);if(y==79||test==12){write_ioreg(REG_BG0HOFS,test==12?y:47);gba_journal_regs[0]|=1u<<8;}update_scanline();}
  {unsigned bc=read_ioreg(REG_BLDCNT);bool brightness=(bc&0x80)&&(bc&63)&&(read_ioreg(REG_BLDY)&31);
#ifndef GIX_NO_BRIGHTNESS_FALLBACK
   /* Production: the GPU tables fade the old way, so a frame with a brightness effect is drawn by the direct renderer. */
   if(brightness){assert(gba_index_frame()->fallback&GIX_BRIGHTNESS);brightness_frames++;continue;}
#else
   (void)brightness;
#endif
  }
  gba_index_raster(expected,NULL,160);
  unsigned errors=0;for(unsigned i=0;i<38400;i++)if(cpu[i]!=expected[i]){if(errors<3)fprintf(stderr,"test%u pixel%u cpu%x gpu%x\n",test,i,cpu[i],expected[i]);errors++;}
  assert(!errors);assert(!gba_index_frame()->fallback);
  if(test==12)assert(gba_index_frame()->nb==160);
 }
#ifndef GIX_NO_BRIGHTNESS_FALLBACK
 transitions();      /* the route changes only exist with the production fallback */
#endif
 assert(brightness_frames||getenv("GIX_NO_BRIGHTNESS_FALLBACK_BUILD"));
 puts("PASS indexed text/OBJ priority, palette, flips, windows, blend and register bands");
}
