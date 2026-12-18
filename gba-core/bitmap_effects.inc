/* SPDX-License-Identifier: GPL-2.0-or-later */
#if !BB_BITMAP_PALETTE_ONLY
  u32 control = read_ioreg(REG_BLDCNT);
  unsigned effect = enable_flags & 0x20 ? (control >> 6) & 3 : 0;
  bool translucent = obj_alpha_count[read_ioreg(REG_VCOUNT)] > 0;
  if (!effect && !translucent) {
    bitmap_mode_renderers.fullcolor(start,end,scanline,enable_flags);
    return;
  }
  u32 pixels[240];
  bitmap_mode_renderers.stacked(start,end,pixels,enable_flags);
#endif
  unsigned alpha = read_ioreg(REG_BLDALPHA);
  unsigned a = MIN(16, alpha & 31), b = MIN(16, (alpha >> 8) & 31);
  unsigned y = MIN(16, read_ioreg(REG_BLDY) & 31);
  for (unsigned x=start; x<end; x++) {
    u32 pair = pixels[x], top = pair & 65535, below = pair >> 16;
#if BB_BITMAP_PALETTE_ONLY
    u16 c = palette_ram_converted[top & 511];
#else
    u16 c = top & 0x1000 ? bitmap_effect_colors[x] : palette_ram_converted[top & 511];
#endif
    bool blend = (below & 0x400) && ((top & 0x800) || (effect == 1 && (top & 0x200)));
    if (blend) {
#if BB_BITMAP_PALETTE_ONLY
      u16 d = palette_ram_converted[below & 511];
#else
      u16 d = below & 0x1000 ? bitmap_effect_colors[x] : palette_ram_converted[below & 511];
#endif
#ifdef USE_XBGR1555_FORMAT
      const unsigned shifts[3] = {0,5,10};
#else
      const unsigned shifts[3] = {0,6,11};
#endif
      unsigned result=0;
      for (unsigned i=0;i<3;i++) {
        unsigned shift=shifts[i];
        unsigned value=(((c>>shift)&31)*a+((d>>shift)&31)*b)>>4;
        result |= MIN(31,value)<<shift;
      }
      c=result;
    } else if ((top & 0x200) && effect >= 2) {
      c=effect_brightness(c,y,effect == 2);
    }
    scanline[x]=c;
  }
