/* GPL-2.0-or-later. Color transforms are independent of the renderer and SDK. */
#include "gba_color.h"
#include "gba_upload.h"
#include <math.h>
#include <string.h>
/* The core's existing correction table, in RGB555 index order. */
#ifdef __3DS__
extern const uint16_t gpsp_gba_cc_lut[];
#define correction gpsp_gba_cc_lut
#else
extern const uint16_t gba_cc_lut[];
#define correction gba_cc_lut
#endif
const char *const gba_color_names[GBA_COLOR_COUNT]={"Original (vivid)","Corrected","Soft","Bright"};
const char *gba_color_name(int color)
{
 return gba_color_names[color>=0 && color<GBA_COLOR_COUNT?color:0];
}
void gba_color_table(uint16_t table[65536], int color)
{
 unsigned curve[64],curve5[32];
 for(unsigned i=0;i<64;i++)curve[i]=(unsigned)(powf(i/63.0f,0.8f)*63+0.5f);
 for(unsigned i=0;i<32;i++)curve5[i]=(unsigned)(powf(i/31.0f,0.8f)*31+0.5f);
 for(unsigned i=0;i<65536;i++) {
  unsigned corrected=correction[((i&0xffc0)>>1)|(i&31)];
  unsigned r=i>>11,g=i>>5&63,b=i&31;
  if(color==GBA_COLOR_CORRECTED)table[i]=corrected;
  else if(color==GBA_COLOR_SOFT) {
   /* Half of the original color, half of the GBA LCD correction. */
   r=(r+(corrected>>11)+1)/2;
   g=(g+(corrected>>5&63)+1)/2;
   b=(b+(corrected&31)+1)/2;
   table[i]=(r<<11)|(g<<5)|b;
  } else if(color==GBA_COLOR_BRIGHT) {
   table[i]=(curve5[r]<<11)|(curve[g]<<5)|curve5[b];
  } else table[i]=i;
 }
}
static inline uint16_t lookup_pixel(const unsigned char *in, const uint16_t *table)
{
 uint16_t source;
 memcpy(&source,in,sizeof(source));
 return table[source];
}

static inline void upload_color_block(uint16_t *out, const unsigned char *top,
                                      const unsigned char *bottom, const uint16_t *table)
{
 out[0]=lookup_pixel(top,table);
 out[1]=lookup_pixel(top+2,table);
 out[2]=lookup_pixel(bottom,table);
 out[3]=lookup_pixel(bottom+2,table);
}

#ifdef __3DS__
__attribute__((section(".gba_upload.text")))
#endif
void gba_color_upload(uint16_t *out,const void *pixels,size_t pitch,const uint16_t table[65536])
{
 if(!table) {
  gba_upload_tiles_paired(out,pixels,pitch);
  return;
 }
 for(unsigned y=0;y<160;y+=2) {
  const unsigned char *top=(const unsigned char *)pixels+y*pitch;
  const unsigned char *bottom=top+pitch;
  unsigned row=((y&2)<<2)|((y&4)<<3);
  uint16_t *tile=out+(y>>3)*32*64+row;
  for(unsigned x=0;x<240;x+=8,tile+=64,top+=16,bottom+=16) {
   upload_color_block(tile,top,bottom,table);
   upload_color_block(tile+4,top+4,bottom+4,table);
   upload_color_block(tile+16,top+8,bottom+8,table);
   upload_color_block(tile+20,top+12,bottom+12,table);
  }
 }
}
