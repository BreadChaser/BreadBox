/* Layered 3D hole fill. A hole is a pixel no layer draws in one eye while the flat
 * (unshifted) picture has a layer there: a layer moved away and nothing behind it was
 * drawn, so the backdrop showed. A gap between two drawn areas (or against the screen
 * edge) is filled with the nearest tile of a text background on the same row (whole
 * tiles of the map, 8 each way), taken only from the layer that left the hole or a
 * layer behind it; with no such tile, the nearest drawn pixel on the far layer's side.
 * Only a gap is filled: the edge a layer leaves next to plain backdrop stays, so logos
 * and text do not grow. Eye pictures are touched only at hole pixels. Rows the fill does
 * not handle are as before: windows, a faded backdrop, active mosaic (background or
 * sprite), and holes under a semi-transparent layer (its blend is already in the pixel).
 * Rotating probe rows look for new gaps. Other rows near a recent gap also
 * qualify. For blended rows the compositor supplies the backdrop columns.
 * Only narrow backdrop runs are checked against the unshifted layers.
 * All layer work counts against HOLE_FRAME_WORK; a frame that reaches it leaves the rows
 * from there down as before, and the next frames leave the same rows alone (more only when there
 * is room), so the filled rows do not change while the scene is still. */
// The helpers use reserved GBA slots or the menu alignment gaps. Pinned entry points stay fixed.
// Build the rare repair path for size.
#define HOLE_PLACE(n) __attribute__((optimize("Os"),section(".bb_menu.text.gba_hole_" #n)))   // may be inlined into its caller
#define HOLE_TEXT(n) __attribute__((noinline,optimize("Os"),section(".bb_menu.text.gba_hole_" #n)))
#define HOLE_SLOT(n) __attribute__((noinline,optimize("Os"),section(".gba_hole.text." #n)))
#ifndef HOLE_FRAME_WORK
#define HOLE_FRAME_WORK 5000   // layer renders per frame (the two real scenes used up to 4,700)
#endif
#define HOLE_ROW_RUNS 4        // narrow backdrop runs per eye and row; more is dither or noise
#define HOLE_SENT 0x0821u      // a colour the GBA cannot make (green's low bit is always 0)
#define HOLE_ALL 1             // flags: every row this frame
#define HOLE_CUT 2             // every row next frame
#define HOLE_QUIET 4           // no holes last frame
struct HoleFill {
  u32 cur[5], act[5];   // bit per picture row within four rows of a confirmed gap
  u16 work;             // layer renders spent this frame
  u8 fails;             // two bits a layer: consecutive misses of its tile search (skipped from the third, until the next 16 rows)
  u8 flags;
  u8 phase:3, band:4;
  u8 cut, calm;         // cut: 0, or the first row the work limit left alone last time (the same rows every frame); calm: frames in a row with room
  u8 map_pairs;         // matching text-layer pairs on the preceding frame
#ifdef BB_GBA_HOLE_STATS
  u32 scanned, runs, windows, renders, tile_px, smear_px;
#endif
};
#ifndef BB_GBA_HOLE_STATS
static_assert(sizeof(HoleFill)<=52, "keep the stereo fill state within 52 bytes");
#endif
__attribute__((section(".bb_late.bss"))) static HoleFill hole_fill;   // the zeroed state of the late pool: nothing pinned moves
#ifdef BB_GBA_HOLE_FILL_SWITCH
extern "C" { int gba_stereo_hole_fill_off; }   // test-hook builds only (A/B captures): 1 = rows as before
#define HOLE_FILL_ENABLED (!gba_stereo_hole_fill_off)
#else
#define HOLE_FILL_ENABLED 1
#endif
#ifdef BB_GBA_HOLE_STATS
extern "C" void *gba_stereo_hole_stats(void) { return &hole_fill; }
#define HOLE_COUNT(f) (++hole_fill.f)
#else
#define HOLE_COUNT(f) ((void)0)
#endif

// A postcard or rewind can replace the map without resetting stereo.
extern "C" __attribute__((section(".gba_sram_timing.text")))
void video_reset_map_pairs(void) { hole_fill.map_pairs=0; }

// A game can draw the floor and furniture on different planes of one map.
// Sample at row zero, before either compositor reads the shared depths. A
// separate tile set or an effect layer can be independent even at equal scroll.
HOLE_TEXT(map_depth) static void stereo_map_depth(void) {
  const unsigned display=read_ioreg(REG_DISPCNT), blend=read_ioreg(REG_BLDCNT);
  const unsigned mode=display&7;
  const unsigned text=(display>>8)&(mode==0 ? 15 : mode==1 ? 3 : 0);
  const unsigned previous=stereo_ramp ? hole_fill.map_pairs : 0;
  hole_fill.map_pairs=0;
  if((display&0x80) || !(text&(text-1)) || ((blend&0xc0) && (blend&text))) return;

  // A chance crossing must persist for two frames. On separation the normal
  // 1/8-pixel ramp takes eight frames to produce even a one-pixel eye shift
  // from screen depth. Never change the targets or the actor's own offset.
  unsigned pair=1;
  for(unsigned a=0;a<3;a++) for(unsigned b=a+1;b<4;b++,pair<<=1) {
    if(!(text>>a&1) || !(text>>b&1)) continue;
    if((read_ioreg(REG_BGxCNT(a))^read_ioreg(REG_BGxCNT(b)))&0xc08c) continue;
    if((read_ioreg(REG_BGxHOFS(a))^read_ioreg(REG_BGxHOFS(b)))&511) continue;
    if((read_ioreg(REG_BGxVOFS(a))^read_ioreg(REG_BGxVOFS(b)))&511) continue;
    // Two unused scroll registers also match. Require evidence of scroll
    // before joining, but let a moving map pass through the origin.
    if(!(previous&pair) && !((read_ioreg(REG_BGxHOFS(a))|read_ioreg(REG_BGxVOFS(a)))&511)) continue;
    hole_fill.map_pairs|=pair;
    if(previous&pair) {
      // Use the nearer playfield plane, so actors remain just in front.
      int plane=MIN(stereo_depth[a],stereo_depth[b]);
      stereo_depth[a]=stereo_depth[b]=plane;
      // OBJ wins priority ties. Bring scenery such as reflections along
      // with the floor it covers, without moving the HUD or the actor.
      unsigned back=MAX(read_ioreg(REG_BGxCNT(a))&3,read_ioreg(REG_BGxCNT(b))&3);
      for(unsigned p=1;p<=back;p++)
        if(stereo_target[4+p]>0) stereo_depth[4+p]=MIN(stereo_depth[4+p],plane-2*256);
    }
  }
}

// Called once per 3D frame, at row 0.
HOLE_SLOT(frame_start) static void hole_frame_start(void) {
  HoleFill &h=hole_fill;
  if(h.work>=HOLE_FRAME_WORK-HOLE_FRAME_WORK/8) h.calm=0;
  else if(h.cut && ++h.calm>=8) { h.calm=0; h.cut=h.cut+8<160 ? h.cut+8 : 0; }   // eight calm frames in a row: try 8 more rows
  const bool cut=(h.flags&HOLE_CUT)!=0;
  u32 any=0;
  for(unsigned i=0;i<5;i++) {
    const u32 v=h.cur[i];
    h.act[i]=cut ? ~0u : v;
    any|=v;
    h.cur[i]=0;
  }
  h.flags=any ? 0 : HOLE_QUIET;
  h.fails=0;
  h.work=0;
  h.phase=(h.phase+1)&7;
  stereo_map_depth();
}

struct HoleTextRow {
  const u16 *map;
  const u8 *tiles;
  unsigned scroll, width_mask, tile_bytes;
  int flip_y;
};

struct HoleTile {
  const u8 *pixels;
  unsigned entry, first, count;
};

// Match render_scanline_text_fast's map blocks and character row addressing.
HOLE_PLACE(text_row) static HoleTextRow hole_text_row(unsigned layer, unsigned y, unsigned scroll) {
  const unsigned control=read_ioreg(REG_BGxCNT(layer));
  const unsigned xmask=control&0x4000 ? 511 : 255;
  const unsigned v=(y+read_ioreg(REG_BGxVOFS(layer))) & (control&0x8000 ? 511 : 255);
  unsigned block=(control>>8)&31;
  if(v&256) block+=(xmask+1)/256;
  const unsigned bytes=control&0x80 ? 8 : 4;
  const unsigned row=v&7;
  return {reinterpret_cast<const u16 *>(vram+block*2048)+(v&248)*4,
          vram+((control>>2)&3)*16384+row*bytes, scroll, xmask, bytes,
          (7-2*(int)row)*(int)bytes};
}

static inline __attribute__((always_inline)) HoleTile hole_tile(const HoleTextRow &row, int shift, unsigned x, unsigned end) {
  const unsigned sx=(x+row.scroll+shift)&row.width_mask;
  const unsigned cell=((sx>>3)&31)+((sx&256)<<2);
  const unsigned entry=eswap16(row.map[cell]);
  int offset=(row.tiles-vram)+(entry&1023)*row.tile_bytes*8;
  if(entry&0x800) offset+=row.flip_y;
  const u8 *pixels=offset<=(int)(sizeof(vram)-row.tile_bytes) ? vram+offset : NULL;
  const unsigned first=sx&7;
  return {pixels,entry,first,MIN(end-x,8-first)};
}

// Color only the still-missing pixels in this span. A transparent index leaves
// the destination and its pending bit alone.
HOLE_SLOT(text_pixels) static u32 hole_text_pixels(const HoleTextRow &row, int shift,
    unsigned a, unsigned b, u32 pending, u16 *out) {
  unsigned x=a;
  while(x<b) {
    const HoleTile tile=hole_tile(row,shift,x,b);
    u32 want=(pending>>(x-a))&((1u<<tile.count)-1);
    if(tile.pixels && want) {
      const unsigned flip=tile.entry&0x400 ? 7 : 0;
      const bool packed4=row.tile_bytes==4;
      const u32 packed=packed4 ? eswap32(*reinterpret_cast<const u32 *>(tile.pixels)) : 0;
      const u16 *palette=palette_ram_converted+(packed4 ? (tile.entry>>12)*16 : 0);
      for(;want;want&=want-1) {
        const unsigned i=__builtin_ctz(want);
        const unsigned column=(tile.first+i)^flip;
        const unsigned idx=packed4 ? (packed>>(column*4))&15 : tile.pixels[column];
        if(idx) {
          out[x+i]=palette[idx];
          pending &= ~(1u<<(x-a+i));
          HOLE_COUNT(tile_px);
        }
      }
    }
    x+=tile.count;
  }
  return pending;
}

HOLE_PLACE(opaque_nibbles) static unsigned hole_opaque_nibbles(u32 packed) {
  u32 bits=packed|(packed>>1);
  bits=(bits|(bits>>2))&0x11111111u;
  bits=(bits|(bits>>3))&0x03030303u;
  bits=(bits|(bits>>6))&0x000f000fu;
  return (bits|(bits>>12))&255;
}

HOLE_PLACE(reverse_bits) static unsigned hole_reverse_bits(unsigned bits) {
  bits=((bits&0x55)<<1)|((bits>>1)&0x55);
  bits=((bits&0x33)<<2)|((bits>>2)&0x33);
  return ((bits&0x0f)<<4)|(bits>>4);
}

HOLE_SLOT(text_coverage) static u32 hole_text_coverage(const HoleTextRow &row, int shift, unsigned a, unsigned b) {
  u32 covered=0;
  for(unsigned x=a;x<b;) {
    const HoleTile tile=hole_tile(row,shift,x,b);
    if(!tile.pixels) {
      x+=tile.count;
      continue;
    }
    unsigned bits=0;
    if(row.tile_bytes==4) {
      const u32 packed=eswap32(*reinterpret_cast<const u32 *>(tile.pixels));
      if(packed) bits=hole_opaque_nibbles(packed);
    } else {
      for(unsigned i=0;i<8;i++) bits |= (tile.pixels[i]!=0)<<i;
    }
    if(tile.entry&0x400) bits=hole_reverse_bits(bits);
    bits=(bits>>tile.first)&((1u<<tile.count)-1);
    covered |= bits<<(x-a);
    x+=tile.count;
  }
  return covered;
}

HOLE_SLOT(layer_coverage) static u32 hole_layer_coverage(u16 *tmp, unsigned layer, unsigned mode, int shift,
    unsigned a, unsigned b, const HoleTextRow *text) {
  if(!(layer&4) && !(mode && layer>=2)) return hole_text_coverage(text[layer],-shift,a,b);
  for(unsigned x=a;x<b;x++) tmp[x]=HOLE_SENT;
  if(layer&4) {
    const unsigned priority=layer&3;
    stereo_obj_shift[priority]=shift;
    render_scanline_objs<u16,FULLCOLOR>(priority,a,b,tmp,&palette_ram_converted[0x100]);
    stereo_obj_shift[priority]=0;
  } else {
    const s32 ax=affine_reference_x[layer-2], ay=affine_reference_y[layer-2];
    affine_reference_x[layer-2]=ax-shift*(s16)read_ioreg(REG_BGxPA(layer));
    affine_reference_y[layer-2]=ay-shift*(s16)read_ioreg(REG_BGxPC(layer));
    render_scanline_affine<u16,FULLCOLOR,false>(layer,a,b,tmp,palette_ram_converted);
    affine_reference_x[layer-2]=ax; affine_reference_y[layer-2]=ay;
  }
  u32 bits=0;
  for(unsigned x=a;x<b;x++) bits|=(u32)(tmp[x]!=HOLE_SENT)<<(x-a);
  return bits;
}

struct HoleCoverage { u32 flat, eye; };

// An empty top palette index is the backdrop. A zero-disparity layer
// cannot cover an empty eye pixel in the unshifted picture.
HOLE_SLOT(cover_indexed) static u32 hole_cover_indexed(u16 *tmp, s8 *owner,
    unsigned a, unsigned b, unsigned mode, const HoleTextRow *text, const int *half) {
  u32 flat=0;
  u32 remaining=(1u<<(b-a))-1;
  for (unsigned n=layer_count;n-- && remaining;) {
    const unsigned layer=layer_order[n];
    const int depth=half[(layer&4) ? 4+(layer&3) : layer];
    if (!depth) continue;
    u32 coverage=0;
    const StereoBaseSpan &base=stereo_base_spans[0];
    const int cached_a=(int)a-depth, cached_b=(int)b-depth;
    // The base cache contains the left eye, before the other layers are drawn.
    if(!n && stereo_base_count==1 && base.layer==layer && base.width==4 &&
        cached_a>=(int)base.start && cached_b<=(int)base.end) {
      const u32 *row=stereo_base_row+base.offset/4;
      for(int x=cached_a;x<cached_b;x++)
        coverage|=(u32)((row[x-base.start]&511)!=0)<<(x-cached_a);
    } else {
      coverage=hole_layer_coverage(tmp,layer,mode,0,a,b,text);
      ++hole_fill.work;
    }
    const u32 owned=remaining&coverage;
    for (u32 bits=owned;bits;bits&=bits-1) owner[__builtin_ctz(bits)]=depth;
    remaining &= ~owned;
    flat|=owned;
  }
  HOLE_COUNT(windows);
  return flat;
}

// Walk the layers once. A layer at screen depth supplies the same opacity
// mask to the unshifted picture and the eye. Stop when every needed pixel
// has an owner, and keep that frontmost layer's depth for the tile search.
HOLE_SLOT(cover) static HoleCoverage hole_cover(u16 *tmp, s8 *owner, int eye, unsigned a, unsigned b,
    unsigned mode, const HoleTextRow *text, const int *half) {
  const u32 span=(1u<<(b-a))-1;
  HoleCoverage result={0,0};
  for(unsigned n=layer_count;n--;) {
    const unsigned layer=layer_order[n];
    const int depth=half[(layer&4) ? 4+(layer&3) : layer];
    u32 flat=0, shifted=0;
    const bool need_flat=result.flat!=span;
    const unsigned width=b-a, disparity=depth<0 ? -depth : depth;
    const bool paired=need_flat && !(layer&4) && !(mode && layer>=2) && disparity+width<32;
    if(paired) {
      const int shift=-eye*depth;
      const u32 combined=hole_text_coverage(text[layer],MIN(0,shift),a,b+disparity);
      flat=(combined>>MAX(0,-shift))&span;
      shifted=(combined>>MAX(0,shift))&span;
    }
    if(need_flat) {
      if(!paired) flat=hole_layer_coverage(tmp,layer,mode,0,a,b,text);
      for(u32 changed=flat&~result.flat;changed;changed&=changed-1)
        owner[__builtin_ctz(changed)]=depth;
      result.flat|=flat;
      ++hole_fill.work;
    }
    const u32 need_eye=(result.flat==span || n==0) ? result.flat : span;
    if((result.eye&need_eye)!=need_eye) {
      if(paired) result.eye|=shifted;
      else if(depth==0 && need_flat) result.eye|=flat;
      else result.eye|=hole_layer_coverage(tmp,layer,mode,eye*depth,a,b,text);
      ++hole_fill.work;
    }
    if(result.eye==span) break;
  }
  HOLE_COUNT(windows);
  return result;
}

// Fill one contiguous proven gap. Keep the far-side neighbor as the fallback
// for pixels with no text tile in range.
HOLE_SLOT(fill_span) static void hole_fill_span(u16 *P, int eye, unsigned ha, unsigned hb, u16 backdrop,
    const unsigned char *cand, unsigned nc, int own, const HoleTextRow *text, const int *half) {
  u32 pending=(1u<<(hb-ha))-1;
  for(unsigned i=0;i<nc&&pending;i++) {
    const unsigned layer=cand[i];
    if(half[layer]<own || ((hole_fill.fails>>2*layer)&3)>=3) continue;
    const u32 before=pending;
    for(int k=1;k<=8&&pending&&hole_fill.work<HOLE_FRAME_WORK;k++) for(int sg=0;sg<2&&pending;sg++) {
      const int step=((sg==0)==(eye<0)?-k:k);
      pending=hole_text_pixels(text[layer],step*8-half[layer]*eye,ha,hb,pending,P);
      HOLE_COUNT(renders);
      ++hole_fill.work;
    }
    if(pending!=before) hole_fill.fails&=~(3u<<2*layer);
    else hole_fill.fails+=1u<<2*layer;
  }
  while(pending) {
    const unsigned first=__builtin_ctz(pending);
    const unsigned count=__builtin_ctz(~(pending>>first));
    pending &= ~(((1u<<count)-1)<<first);
    const unsigned x=ha+first, end=x+count;
    const int l=x && P[x-1]!=backdrop ? (int)x-1 : -1;
    const int r=end<240 && P[end]!=backdrop ? (int)end : -1;
    const int src=eye<0 ? (l>=0?l:r) : (r>=0?r:l);
    if(src>=0) for(unsigned i=x;i<end;i++) { P[i]=P[src]; HOLE_COUNT(smear_px); }
  }
}

HOLE_PLACE(remember_row) static void hole_remember_row(unsigned y) {
  const unsigned first=y>4 ? y-4 : 0;
  const unsigned end=MIN(y+5,160);
  const unsigned word=first/32;
  const unsigned shift=first%32;
  const u32 mask=(1u<<(end-first))-1;
  hole_fill.cur[word] |= mask<<shift;
  if((end-1)/32!=word) hole_fill.cur[word+1] |= mask>>(32-shift);
}

// Called with both eyes of a row drawn and the registers back at the unshifted picture.
static inline bool hole_scan_row(unsigned y) {
  return HOLE_FILL_ENABLED && (!hole_fill.cut || y<hole_fill.cut) &&
    ((hole_fill.flags&HOLE_ALL) || !((y+hole_fill.phase)&7) || (hole_fill.act[y/32]>>(y%32)&1));
}

// The shorter scanline routine leaves room for this helper before the fixed upload slot.
HOLE_SLOT(row) static void stereo_hole_row(const u32 (*indexed)[240]=nullptr,
    const u32 *backdrop_columns=nullptr) {
  const unsigned y=read_ioreg(REG_VCOUNT);
  if(!hole_scan_row(y)) return;
  if(hole_fill.work>=HOLE_FRAME_WORK) { if(!hole_fill.cut || y<hole_fill.cut) hole_fill.cut=y; return; }
  if(hole_fill.band!=y>>4) { hole_fill.band=y>>4; hole_fill.fails=0; }
  const u16 dispcnt=read_ioreg(REG_DISPCNT), bld=read_ioreg(REG_BLDCNT);
  const unsigned mode=dispcnt&7, effect=(bld>>6)&3;
  if(dispcnt&0xe000) return;                                                 // windows: rows as before
  if(effect>=2 && (bld&0x20) && (read_ioreg(REG_BLDY)&0x1f)) return;       // faded backdrop: rows as before
  const unsigned enabled=(dispcnt>>8)&active_layers[mode];
  if((enabled&16) && (read_ioreg(REG_MOSAIC)&0xff00)) return;               // sprite mosaic: as before
  for(unsigned bg=0;bg<4;bg++) {
    if((enabled>>bg&1) && (read_ioreg(REG_BGxCNT(bg))&0x40) && (read_ioreg(REG_MOSAIC)&0xff)) return;   // mosaic: as before
  }
  const int *half=stereo_half;
  int big=0;
  unsigned char cand[4]; unsigned nc=0;
  for(unsigned n=0;n<layer_count;n++) {
    unsigned l=layer_order[n];
    int h=half[(l&4) ? 4+(l&3) : l];
    if(h>big) big=h;
    if(-h>big) big=-h;
    // back to front, text layers only (an affine layer has no tile to repeat); a layer an effect
    // acts on would need the effect applied to its tile
    if(!(l&4) && !(mode && l>=2) && !(effect && (bld>>l&1))) cand[nc++]=l;
  }
  if(!layer_count || !big) return;   // no layer is moved: nothing can open (one moved layer still opens the screen edge)
  const unsigned wide=MIN(2*big,31);   // real eye shifts give at most eight pixels
  HOLE_COUNT(scanned);
  u16 *eyes[2]={get_screen_pixels()+y*get_screen_pitch(), stereo_right+y*240};
  const u16 backdrop=palette_ram_converted[0];
  u16 scratch[240];
  s8 owner[32];
  HoleTextRow text[4];
  bool prepared=false;
  bool repaired=false;
  for(int e=0;e<2;e++) {
    u16 *P=eyes[e];
    unsigned nruns=0;
    const u32 *indexes=indexed ? indexed[e] : nullptr;
    const u32 columns=indexes ? backdrop_columns[e] : 0x3fffffffu;
    for(unsigned x=0;x<240;) {
      const u32 remaining=columns & (~0u<<(x/8));
      if(!remaining) break;
      const unsigned first=__builtin_ctz(remaining);
      const unsigned end=first*8+8*__builtin_ctz(~(remaining>>first));
      x=MAX(x,first*8);
      if(indexes) {
        while(x<end && (indexes[x]&511)) ++x;
      } else {
        while(x<end && P[x]!=backdrop) ++x;
      }
      if(x==end) continue;
      const unsigned a=x;
      if(indexes) {
        while(x<end && !(indexes[x]&511)) ++x;
      } else {
        while(x<end && P[x]==backdrop) ++x;
      }
      if(x-a>wide) continue;
      if(hole_fill.work>=HOLE_FRAME_WORK) { if(!hole_fill.cut || y<hole_fill.cut) hole_fill.cut=y; break; }
      if(++nruns>HOLE_ROW_RUNS) break;
      HOLE_COUNT(runs);
      if(!prepared) {
        for(unsigned bg=0;bg<4;bg++)
          if((enabled>>bg&1) && !(mode && bg>=2)) text[bg]=hole_text_row(bg,y,read_ioreg(REG_BGxHOFS(bg)));
        prepared=true;
      }
      const HoleCoverage coverage=indexes ?
        HoleCoverage{hole_cover_indexed(scratch,owner,a,x,mode,text,half),0} :
        hole_cover(scratch,owner,e?1:-1,a,x,mode,text,half);
      const u32 eye_cover=coverage.eye;
      u32 holes=coverage.flat&~eye_cover;
      while(holes) {
        const unsigned first=__builtin_ctz(holes);
        const unsigned count=__builtin_ctz(~(holes>>first));
        holes &= ~(((1u<<count)-1)<<first);
        const unsigned ha=a+first, end=ha+count;
        // Keep edges that lead into open backdrop.
        if((first && !(eye_cover>>(first-1)&1)) || (end<x && !(eye_cover>>(end-a)&1))) continue;
        int own=owner[first];
        for(unsigned i=first+1;i<first+count;i++) own=MAX(own,owner[i]);
        hole_fill_span(P,e?1:-1,ha,end,backdrop,cand,nc,own,text,half);
        repaired=true;
      }
    }
  }
  if(repaired) {
    hole_remember_row(y);
    if(hole_fill.flags&HOLE_QUIET) hole_fill.flags|=HOLE_ALL|HOLE_CUT;
  }
}
