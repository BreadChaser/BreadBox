/* GPL-2.0-or-later. Colour fades of the palette, blend and backdrop paths against the GBA's arithmetic (GBATEK). */
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstring>
#include "../../gba-core/video.cc"
extern "C" {
unsigned gba_index_enabled;
void gba_journal_row(unsigned,int) {}
void reload_timing_info(void) {}   /* video_reload_counters rebuilds the wait states (gba_memory.c) */
const GixFrame *gba_index_frame(void){return NULL;}
int gba_index_row(unsigned,const int*,int){return 0;}
void gba_index_raster(uint16_t*,uint16_t*,unsigned){}
u16 io_registers[512],oam_ram[512],palette_ram_converted[512];
u8 vram[96*1024];u32 reg[64],skip_next_frame;int sprite_limit=1;
}
/* GBATEK, per 5-bit channel: brighten I + (31-I)*EVY/16, darken I - I*EVY/16, truncated once. */
static unsigned model(unsigned c,unsigned y,bool up) {
 return up?c+((31-c)*y)/16:c-(c*y)/16;
}
static u16 expect(unsigned c555,unsigned y,bool up) {
 const unsigned faded=model(c555&31,y,up)|model((c555>>5)&31,y,up)<<5|model((c555>>10)&31,y,up)<<10;
 return convert_palette(faded);
}
/* A fade to white ends on the picture's white (the palette's 0x7FFF) and a fade to black on black, in every channel and
 * format. Every level of every channel, every BLDY including the clamp above 16, through the palette, blend-resolver and
 * backdrop paths. */
static void fade_endpoints() {
const u16 white=convert_palette(0x7FFF);
 for(unsigned bldy=0;bldy<32;bldy++)for(unsigned level=0;level<32;level++)for(unsigned ch=0;ch<3;ch++)for(bool up:{false,true}){
  u16 c555=level<<(5*ch),native=convert_palette(c555);
  write_ioreg(REG_BLDY,bldy);
  palette_ram_converted[5]=native;u16 line[1]={u16(0x200|5)};
  if(up)merge_brightness<BLEND_BRIGHT>(0,1,line);else merge_brightness<BLEND_DARK>(0,1,line);
  palette_ram_converted[0]=native;write_ioreg(REG_BLDCNT,(up?2:3)<<6|0x20);u16 row[1]={0};render_backdrop(0,1,row,0x3F);
  write_ioreg(REG_BLDALPHA,0x1010);u32 src[1]={0x200u|5u};u16 dst[1]={0};
  if(up)merge_blend<BLEND_BRIGHT,true>(0,1,dst,src);else merge_blend<BLEND_DARK,true>(0,1,dst,src);
  u16 want=expect(c555,bldy>16?16:bldy,up);
  if(line[0]!=want||row[0]!=want||dst[0]!=want){fprintf(stderr,"endpoints bldy %u level %u channel %u up %d: palette %04x backdrop %04x blend %04x, want %04x\n",bldy,level,ch,up,line[0],row[0],dst[0],want);assert(0);}
  if(bldy>=16)assert(want==(up?white:0));
 }
}
/* F-Zero: Maximum Velocity, race camera, row 32: HBlank DMA0 sets BLDY 8, BLDCNT 0x3FAC brightens the backdrop
 * 0x4E08. The GBA's formula gives 0x66F3; gpSP's packed fade gave 0x62F3, mGBA's 32-bit build shows 0x6714. */
static void fzero_horizon_row() {
 palette_ram_converted[0]=convert_palette(0x4E08);
 write_ioreg(REG_BLDCNT,0x3FAC);write_ioreg(REG_BLDALPHA,0x0808);write_ioreg(REG_BLDY,8);
 u16 row[240];memset(row,0,sizeof(row));
 render_backdrop(0,240,row,0x3F);
 const u16 gba=convert_palette(0x66F3);
 for(unsigned x=0;x<240;x++)if(row[x]!=gba){fprintf(stderr,"F-Zero row 32 x=%u: %04x, GBA %04x\n",x,row[x],gba);assert(0);}
}
/* The GBATEK fade of an RGB565 (or XBGR1555) picture value: an independent model of what every first-target pixel becomes. */
static u16 fade_native(u16 n,unsigned y,bool up)
{
#ifdef USE_XBGR1555_FORMAT
 return model(n&31,y,up)|model((n>>5)&31,y,up)<<5|model((n>>10)&31,y,up)<<10;
#else
 return model(n>>11,y,up)<<11|model((n>>6)&31,y,up)<<6|model(n&31,y,up);
#endif
}
/* Whole frames through the production scanline path in modes 0, 1 and 2 (text and affine backgrounds over random VRAM),
 * every layer and the backdrop first targets, the fade changing every row as an HBlank DMA does (brighten and darken,
 * BLDY 0..31): each pixel equals the GBATEK fade of the same pixel drawn without the effect. */
static u16 screen[240*160],plain[240*160];
static void render_frame(unsigned mode,bool effect)
{
 affine_reference_x[0]=affine_reference_y[0]=affine_reference_x[1]=affine_reference_y[1]=0;
 for(unsigned row=0;row<160;row++){
  write_ioreg(REG_BLDCNT,effect?((row&1?2:3)<<6|0x3F):0);
  write_ioreg(REG_BLDY,(row*7)&31);
  write_ioreg(REG_VCOUNT,row);update_scanline();
 }
 (void)mode;
}
static void scanline_sweep()
{
 gba_screen_pixels=screen;
 for(unsigned mode=0;mode<=2;mode++){
  memset(io_registers,0,sizeof(io_registers));
  for(unsigned i=0;i<sizeof(vram);i++)vram[i]=(i*2654435761u>>13)&255;
  for(unsigned i=0;i<512;i++){unsigned c=(i*997+i*i*13)&32767;palette_ram_converted[i]=convert_palette(c);}
  for(unsigned i=0;i<128;i++){oam_ram[i*4]=0x200;oam_ram[i*4+1]=0;oam_ram[i*4+2]=0;}   /* sprites off */
  write_ioreg(REG_DISPCNT,mode|0x0F00);
  for(unsigned bg=0;bg<4;bg++)write_ioreg(REG_BGxCNT(bg),bg|((bg*2)<<2)|((8+bg*4)<<8)|(mode&&bg>=2?0x4000:0));
  write_ioreg(REG_BG2PA,256);write_ioreg(REG_BG2PD,256);write_ioreg(REG_BG3PA,256);write_ioreg(REG_BG3PD,256);
  reg[OAM_UPDATED]=1;
  render_frame(mode,false);memcpy(plain,screen,sizeof(plain));
  render_frame(mode,true);
  for(unsigned row=0;row<160;row++)for(unsigned x=0;x<240;x++){
   unsigned y=(row*7)&31;u16 want=fade_native(plain[row*240+x],y>16?16:y,row&1);   /* odd rows brighten, even rows darken */
   if(screen[row*240+x]!=want){fprintf(stderr,"mode %u row %u x %u: %04x, want %04x (plain %04x)\n",mode,row,x,screen[row*240+x],want,plain[row*240+x]);assert(0);}
  }
 }
}
/* The OBJ window, no layers: the backdrop outside it (WINOUT effects on) is brightened to white, inside it (OBJ window
 * effects off) it stays as it is. One 8x8 window sprite at x 16, rows 0-7, every pixel opaque. */
static void objwin_backdrop()
{
 gba_screen_pixels=screen;
 memset(io_registers,0,sizeof(io_registers));memset(vram,0,sizeof(vram));
 for(unsigned i=0;i<32;i++)vram[0x10000+32+i]=0x11;   /* OBJ tile 1, colour 1 everywhere */
 for(unsigned i=0;i<128;i++){oam_ram[i*4]=0x200;oam_ram[i*4+1]=0;oam_ram[i*4+2]=0;}
 oam_ram[0]=0x0800;oam_ram[1]=16;oam_ram[2]=1;   /* attr0: y 0, OBJ-window mode; attr1: x 16; attr2: tile 1 */
 palette_ram_converted[0]=convert_palette(0);
 write_ioreg(REG_DISPCNT,0x9000|0x40);   /* OBJ window, OBJ on, 1D mapping, mode 0, no backgrounds */
 write_ioreg(REG_WINOUT,0x0020);         /* outside: effects on; OBJ window: everything off */
 write_ioreg(REG_BLDCNT,0x00A0);write_ioreg(REG_BLDY,16);
 reg[OAM_UPDATED]=1;
 for(unsigned row=0;row<16;row++){write_ioreg(REG_VCOUNT,row);update_scanline();}
 const u16 white=convert_palette(0x7FFF);
 for(unsigned row=0;row<16;row++)for(unsigned x=0;x<240;x++){
  bool inside=row<8 && x>=16 && x<24;u16 want=inside?0:white;
  if(screen[row*240+x]!=want){fprintf(stderr,"OBJ window row %u x %u: %04x, want %04x\n",row,x,screen[row*240+x],want);assert(0);}
 }
}
int main() {
 scanline_sweep();
 objwin_backdrop();
 fzero_horizon_row();
 fade_endpoints();
 for(unsigned y=0;y<=16;y++) {
  write_ioreg(REG_BLDY,y);
  for(unsigned c=0;c<32768;c+=1) {
   u16 native=convert_palette(c);
   for(bool up:{false,true}) {
    u16 want=expect(c,y,up);
    palette_ram_converted[5]=native;
    // palette background path: first-target flag 0x200 with palette index 5
    u16 line[1]={u16(0x200|5)};
    if(up)merge_brightness<BLEND_BRIGHT>(0,1,line);else merge_brightness<BLEND_DARK>(0,1,line);
    assert(line[0]==want);
    // a pixel that is not a first target is left alone
    u16 plain[1]={5};
    if(up)merge_brightness<BLEND_BRIGHT>(0,1,plain);else merge_brightness<BLEND_DARK>(0,1,plain);
    assert(plain[0]==native);
    // the blend resolver (both saturating and plain branches)
    for(unsigned alpha:{0x0808u,0x1010u}) {
     write_ioreg(REG_BLDALPHA,alpha);
     u32 src[1]={0x200u|5u};u16 dst[1]={0};
     if(up)merge_blend<BLEND_BRIGHT,true>(0,1,dst,src);else merge_blend<BLEND_DARK,true>(0,1,dst,src);
     assert(dst[0]==want);
     // a semi-transparent sprite (0x800) that is a first target with nothing to blend with below: faded
     u32 st[1]={0xA00u|5u};
     if(up)merge_blend<BLEND_BRIGHT,true>(0,1,dst,st);else merge_blend<BLEND_DARK,true>(0,1,dst,st);
     assert(dst[0]==want);
     // over a second target it is blended instead (the hardware gives the sprite's blend priority over the fade)
     u32 forced[1]={0x04000000u|(6u<<16)|0xA00u|5u};u16 blended[1]={0};
     palette_ram_converted[6]=convert_palette((c*7+3)&32767);
     if(up)merge_blend<BLEND_BRIGHT,true>(0,1,dst,forced);else merge_blend<BLEND_DARK,true>(0,1,dst,forced);
     merge_blend<BLEND_ONLY,true>(0,1,blended,forced);
     assert(dst[0]==blended[0]);
    }
    // backdrop
    palette_ram_converted[0]=native;
    write_ioreg(REG_BLDCNT,(up?2:3)<<6|0x20);
    u16 row[1]={0};
    render_backdrop(0,1,row,0x3F);
    assert(row[0]==want);
    // a window whose colour-effect bit is clear leaves the backdrop alone (regression: it used to be faded)
    row[0]=0;render_backdrop(0,1,row,0x1F);
    assert(row[0]==native);
    // the bitmap-mode compositor fades with the same arithmetic
    assert(effect_brightness(native,y,up)==want);
   }
  }
 }
 puts("PASS brightness: modes 0-2 whole frames with a per-row fade sweep, OBJ-window backdrop, semi-transparent sprites, white and black endpoints at every level/channel/BLDY, 32768 colours x 17 coefficients x brighten/darken through merge_brightness, merge_blend and render_backdrop, equal to the GBA's arithmetic; backdrop honours the window effect bit");
}
