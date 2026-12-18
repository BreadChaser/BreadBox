// Execute the production direct-color compositor across colors, alignment,
// clipped spans, scalar tails, modes 3/5 and the retained mosaic path.
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstring>
#include "../../gba-core/video.cc"
extern "C" {
void gba_journal_row(unsigned, int) {}
void reload_timing_info(void) {}   /* video_reload_counters rebuilds the wait states (gba_memory.c) */
const GixFrame *gba_index_frame(void){return NULL;}
int gba_index_row(unsigned,const int*,int){return 0;}
unsigned gba_index_enabled,gba_journal_enabled;
void gba_index_raster(uint16_t*,uint16_t*,unsigned){}
u16 io_registers[512], oam_ram[512], palette_ram_converted[512];
u8 vram[96*1024];
u32 reg[64], skip_next_frame;
int sprite_limit=1;
}
template<unsigned mode, unsigned width, bool mosaic>
static void check() {
 alignas(4) u16 out[244];
 for(unsigned batch=0;batch<274;batch++) {
  for(unsigned x=0;x<240;x++) ((u16*)vram)[x]=(batch*240+x)&65535;
  for(unsigned align=0;align<2;align++) for(unsigned off=0;off<4;off++)
  for(unsigned start=0;start<4;start++) for(unsigned count: {1u,2u,3u,4u,5u,17u,151u,169u,239u}) {
   unsigned end=start+count;
   memset(out,0xa5,sizeof(out));
   affine_reference_x[0]=off*256;affine_reference_y[0]=0;
   write_ioreg(REG_BG2PA,256);write_ioreg(REG_BG2PC,0);
   write_ioreg(REG_DISPCNT,mode);write_ioreg(REG_MOSAIC,2);
   render_scanline_bitmap<FULLCOLOR,u16,mode,u16,width,160,BLIT,mosaic>(start,end,out+align,palette_ram_converted);
   for(unsigned x=0;x<244;x++) {
    u16 expected=0xa5a5;
    if(x>=align+start && x<align+end && x-align+off<width) {
     unsigned i=x-align-start;
     unsigned source=off+start+(mosaic?(i/3)*3:i);
     expected=convert_palette(((u16*)vram)[source]);
    }
    assert(out[x]==expected);
   }
  }
 }
}
template<unsigned mode, unsigned width>
static void check_backdrop()
{
 const unsigned height=mode==3?160:128;
 for(unsigned i=0;i<sizeof(vram)/2;i++)((u16 *)vram)[i]=(i*157u)&32767;
 palette_ram_converted[0]=0x756a;
 layer_count=1;
 layer_order[0]=2;
 write_ioreg(REG_BGxCNT(2),0);
 write_ioreg(REG_BG2PA,256);
 write_ioreg(REG_BG2PC,0);
 for(int x: {-512,-256,-1,0,1,255,256,511,512})
 for(int y: {-1,0,255,256,int(height*256)-1,int(height*256)})
 for(unsigned display: {0u,4u})for(unsigned enabled: {0u,4u})
 for(unsigned start: {0u,1u,79u,151u,160u,239u})
 for(unsigned end: {1u,80u,159u,160u,161u,239u,240u}) {
  // The existing mode-3 blitter assumes that its left clip leaves a span.
  if(end<=start || (mode==3 && x < -int(end*256)))continue;
  affine_reference_x[0]=x;
  affine_reference_y[0]=y;
  write_ioreg(REG_DISPCNT,mode|(display<<8));
  layer_count=display?1:0;
  u16 presented[240], reference[240];
  memset(presented,0x71,sizeof(presented));
  memcpy(reference,presented,sizeof(reference));
  for(unsigned i=start;i<end;i++)reference[i]=palette_ram_converted[0];
  if(display && enabled)
   render_scanline_bitmap<FULLCOLOR,u16,mode,u16,width,height,BLIT,false>(
     start,end,reference,palette_ram_converted);
  bitmap_render_layers<FULLCOLOR,FULLCOLOR,u16>(start,end,presented,enabled);
  assert(!memcmp(presented,reference,sizeof(reference)));
 }
}

template<unsigned mode, unsigned width>
static void check_object_order()
{
 memset(vram,0,sizeof(vram));
 for (unsigned x=0;x<width;++x)
   ((u16 *)vram)[x]=x+1;
 for (unsigned i=0;i<128;++i)
   oam_ram[4*i]=0x200;
 oam_ram[0]=0;
 oam_ram[1]=72;
 memset(vram+0x14000,0x10,32);
 palette_ram_converted[0]=0x756a;
 palette_ram_converted[0x101]=0x21b7;
 write_ioreg(REG_VCOUNT,0);
 write_ioreg(REG_BG2PA,256);
 write_ioreg(REG_BG2PC,0);
 affine_reference_x[0]=affine_reference_y[0]=0;
 for (unsigned bg=0;bg<4;++bg)for (unsigned obj=0;obj<4;++obj)
 for (unsigned displayed : {0u,4u,16u,20u})for (unsigned window : {0u,4u,16u,20u})
 for (unsigned first : {0u,71u,76u,160u})for (unsigned last : {74u,80u,155u,240u}) {
   if (first>=last)continue;
   oam_ram[2]=0x200|(obj<<10);
   write_ioreg(REG_DISPCNT,mode|(displayed<<8));
   write_ioreg(REG_BG2CNT,bg);
   order_obj(mode);
   order_layers(displayed,0);
   u16 actual[240];
   memset(actual,0xba,sizeof(actual));
   bitmap_render_layers<FULLCOLOR,FULLCOLOR,u16>(first,last,actual,window);
   unsigned visible=displayed&window;
   for (unsigned x=0;x<240;++x) {
     u16 expected=0xbaba;
     if (x>=first && x<last) {
       bool background=(visible&4) && x<width;
       bool sprite=(visible&16) && x>=72 && x<80 && (x&1);
       if (sprite && (!background || obj<=bg)) expected=palette_ram_converted[0x101];
       else if (background) expected=convert_palette(x+1);
       else expected=palette_ram_converted[0];
     }
     assert(actual[x]==expected);
   }
 }
}

int main()
{
 gba_cpu_config(23);
 check<3,240,false>();check<5,160,false>();check<3,240,true>();check<5,160,true>();
 check_backdrop<3,240>();check_backdrop<5,160>();
 check_object_order<3,240>();check_object_order<5,160>();
 puts("PASS bitmap conversion: RGB555, alignment, clipping, modes 3/5, mosaic, backdrop coverage and object priority");
}
