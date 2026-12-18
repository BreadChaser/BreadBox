/* GPL-2.0-or-later. Compare the whole texture against independent addressing. */
static void check_color_uploads(void)
{
 static uint16_t table[65536];
 uint16_t *out=malloc(256*256*sizeof(*out));
 assert(out);
 for(unsigned mode=0;mode<=GBA_COLOR_COUNT;mode++) {
  const uint16_t *conversion=mode<GBA_COLOR_COUNT?table:NULL;
  if(conversion)gba_color_table(table,mode);
  for(unsigned pad=0;pad<4;pad++)for(unsigned alignment=0;alignment<4;alignment++) {
   size_t pitch=480+pad;
   unsigned char *raw=malloc(pitch*160+4);
   assert(raw);
   for(unsigned frame=0;frame<2;frame++) {
    for(unsigned y=0;y<160;y++)for(unsigned x=0;x<240;x++) {
     /* Two frames cover every RGB565 value with varied low/high byte patterns. */
     uint16_t value=(frame*38400+y*240+x)*40503u+11717u;
     memcpy(raw+alignment+y*pitch+2*x,&value,sizeof(value));
    }
    memset(out,0xa7,256*256*sizeof(*out));
    gba_color_upload(out,raw+alignment,pitch,conversion);
    for(unsigned y=0;y<256;y++)for(unsigned x=0;x<256;x++) {
     unsigned at=((y>>3)*32+(x>>3))*64+
         (x&1)+((y&1)<<1)+((x&2)<<1)+((y&2)<<2)+((x&4)<<2)+((y&4)<<3);
     uint16_t expected=0xa7a7;
     if(x<240 && y<160) {
      uint16_t input;
      memcpy(&input,raw+alignment+y*pitch+2*x,sizeof(input));
      expected=conversion?conversion[input]:input;
     }
     assert(out[at]==expected);
    }
   }
   free(raw);
  }
 }
 free(out);
}
