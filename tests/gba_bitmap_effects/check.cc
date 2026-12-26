/* GPL-2.0-or-later. Exercise production bitmap intermediates and composition. */
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstring>
#define BB_BITMAP_HOST_TEST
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
static u16 bright(u16 c,unsigned y,bool up) {
 unsigned out=0;
#ifdef USE_XBGR1555_FORMAT
 const unsigned shifts[]={0,5,10};
#else
 const unsigned shifts[]={0,6,11};
#endif
 for(unsigned shift:shifts){unsigned v=(c>>shift)&31;out|=(up?v+((31-v)*y>>4):v-(v*y>>4))<<shift;}
 return out;
}
static void check_blit_clipping(unsigned mode)
{
  const u16 backdrop = convert_palette(0x03e0);
  const u16 bg_color = convert_palette(0x7c00);
  const u16 obj_color = convert_palette(0x001f);
  const u16 guard = 0xa5a5;
  static u16 row[240];

  memset(io_registers, 0, sizeof(io_registers));
  memset(reg, 0, sizeof(reg));
  memset(palette_ram_converted, 0, sizeof(palette_ram_converted));
  palette_ram_converted[0] = backdrop;
  palette_ram_converted[1] = bg_color;
  palette_ram_converted[0x101] = obj_color;
  if (mode == 3) {
    u16 *fb = reinterpret_cast<u16 *>(vram);
    for (unsigned i = 0; i < 240 * 160; ++i)
      fb[i] = 0x7c00;
  } else {
    memset(vram, 1, 240 * 160);
  }
  memset(vram + 0x14000, 0x11, 64);
  for (unsigned i = 0; i < 128; ++i)
    oam_ram[i * 4] = 0x200;
  oam_ram[0] = 0;
  oam_ram[1] = 52;
  oam_ram[2] = 512;

  write_ioreg(REG_DISPCNT, mode | 0x1400);
  write_ioreg(REG_BG2CNT, 1);
  write_ioreg(REG_BG2PA, 256);
  write_ioreg(REG_BG2PC, 0);
  write_ioreg(REG_VCOUNT, 0);
  write_ioreg(REG_BLDALPHA, 0x0808);
  write_ioreg(REG_BLDY, 8);
  order_obj(mode);
  order_layers(0x14, 0);
  affine_reference_y[0] = 0;

  const struct { u32 start, end; s32 refx; } empty_spans[] = {
    {50, 60, -100 * 256},        // Window ends before the shifted bitmap begins.
    {0, 240, -300 * 256},        // Bitmap starts beyond the right edge of the LCD.
    {50, 60, 220 * 256},         // Window starts after the bitmap ends.
    {50, 60, -60 * 256 + 255},   // Fractional offset still ends before the bitmap.
    {50, 60, 190 * 256},         // Exact right boundary: pixel_x == 240.
  };
  for (unsigned bldcnt : {0u, 0x3f44u, 0x3fa4u}) {
    write_ioreg(REG_BLDCNT, bldcnt);
    const u16 expect_bg = (bldcnt == 0x3fa4u) ? bright(backdrop, 8, true) : backdrop;
    for (const auto &span : empty_spans) {
      for (auto render : {render_bitmap_effects, bb_bitmap_effect_span}) {
        for (auto &pixel : row)
          pixel = guard;
        affine_reference_x[0] = span.refx;
        // Without the span guard, stacked and fullcolor blit write past row[240].
        render(span.start, span.end, row, 0x34);
        for (unsigned x = 0; x < 240; ++x) {
          if (x < span.start || x >= span.end)
            assert(row[x] == guard);
          else if (x >= 52 && x < 60 && span.start <= 52)
            assert(row[x] == obj_color);
          else
            assert(row[x] == expect_bg);
        }
      }
    }
  }

  // Non-empty fractional and partial intersections still draw the exact pixels.
  write_ioreg(REG_BLDCNT, 0);
  const struct { u32 start, end; s32 refx; u32 first, last; } partial_spans[] = {
    {50, 60, -59 * 256, 59, 60},
    {50, 60, -55 * 256, 55, 60},
    {50, 60, 189 * 256 + 255, 50, 51},
  };
  for (const auto &span : partial_spans) {
    for (auto render : {render_bitmap_effects, bb_bitmap_effect_span}) {
      for (auto &pixel : row)
        pixel = guard;
      affine_reference_x[0] = span.refx;
      render(span.start, span.end, row, 0x24);
      for (unsigned x = 0; x < 240; ++x) {
        if (x < span.start || x >= span.end)
          assert(row[x] == guard);
        else if (x >= span.first && x < span.last)
          assert(row[x] == bg_color);
        else
          assert(row[x] == backdrop);
      }
    }
  }
}

static void check_bitmap_row()
{
  // The OBJ-window renderer uses a second scanline as scratch.
  constexpr unsigned words = 2 * GBA_SCREEN_PITCH + 2;
  u16 stock[words] = {}, fast[words] = {};
  stock[0] = fast[0] = 0x8484;
  stock[words - 1] = fast[words - 1] = 0x8484;
  const unsigned mode = read_ioreg(REG_DISPCNT) & 7;
  const unsigned enabled = (read_ioreg(REG_DISPCNT) >> 8) & active_layers[mode];
  order_layers(enabled, read_ioreg(REG_VCOUNT));
  bb_bitmap_host_test_fast = false;
  render_scanline_window(stock + 1);
  bb_bitmap_host_test_fast = true;
  render_scanline_window(fast + 1);
  assert(!memcmp(stock, fast, sizeof stock));
  assert(fast[0] == 0x8484 && fast[words - 1] == 0x8484);
}

static void check_spans()
{
  for (unsigned i = 0; i < 512; ++i)
    palette_ram_converted[i] = convert_palette((i * 243) & 32767);
  for (unsigned i = 0; i < 0x14000; ++i)
    vram[i] = i % 17;
  memset(vram + 0x14000, 0x12, 0x1000);
  for (unsigned i = 0; i < 128; ++i)
    oam_ram[i * 4] = 0x0200;
  oam_ram[0] = 0x0403;  // Semitransparent object from lines 3 through 10.
  oam_ram[1] = 7;
  oam_ram[2] = 0x0200;
  oam_ram[4] = 0x0800;  // Object window.
  oam_ram[5] = 19;
  oam_ram[6] = 0x0200;
  oam_ram[8] = 0;       // Opaque object that can use the non-stacking path.
  oam_ram[9] = 29;
  oam_ram[10] = 0x0200;

  write_ioreg(REG_BLDALPHA, 0x1f09);
  write_ioreg(REG_BLDY, 13);
  write_ioreg(REG_WIN0H, 0x0832);
  write_ioreg(REG_WIN0V, 0x0010);
  const struct { unsigned pa, pc; } transforms[] = {{256, 0}, {193, 0}, {213, 61}};
  for (unsigned mode : {3, 4, 5}) {
    order_obj(mode);
    for (unsigned page : {0, 16}) {
      for (unsigned window : {0, 0x2000, 0x8000, 0xa000}) {
        for (unsigned mask : {0x04, 0x10, 0x14}) {
          write_ioreg(REG_DISPCNT, mode | page | window | (mask << 8));
          write_ioreg(REG_WININ, 0x20 | (mask & (page ? 0x10 : 0x04)));
          write_ioreg(REG_WINOUT, 0x3020 | mask);
          for (unsigned mosaic : {0, 0x21}) {
            write_ioreg(REG_BG2CNT, 1 | (mosaic ? 0x40 : 0));
            write_ioreg(REG_MOSAIC, mosaic);
            for (const auto &transform : transforms) {
              write_ioreg(REG_BG2PA, transform.pa);
              write_ioreg(REG_BG2PC, transform.pc);
              for (unsigned line : {0, 4, 12}) {
                write_ioreg(REG_VCOUNT, line);
                affine_reference_x[0] = 0;
                affine_reference_y[0] = 512 + (line << 8);
                for (unsigned effect = 0; effect < 4; ++effect) {
                  write_ioreg(REG_BLDCNT, 0x0624 | (effect << 6));
                  check_bitmap_row();
                }
              }
            }
          }
        }
      }
    }
  }
}

static void check_clipped_bitmap_spans()
{
  write_ioreg(REG_BG2PA, 256);
  write_ioreg(REG_BG2PC, 0);
  write_ioreg(REG_VCOUNT, 2);
  write_ioreg(REG_BLDCNT, 0);
  write_ioreg(REG_BG2CNT, 0);
  affine_reference_y[0] = 0;
  // These two legal windows see no part of the bitmap.
  for (unsigned mode : {3, 4}) {
    write_ioreg(REG_DISPCNT, mode | 0x400);
    order_layers(4, 2);
    for (s32 origin : {-240, 240}) {
      affine_reference_x[0] = origin * 256;
      for (auto render : {render_bitmap_effects, bb_bitmap_effect_span}) {
        u16 scanline[240];
        for (auto &pixel : scanline)
          pixel = 0x4444;
        render(24, 216, scanline, 4);
        for (unsigned x = 0; x < 240; ++x)
          assert(scanline[x] == (x >= 24 && x < 216 ? palette_ram_converted[0] : 0x4444));
      }
    }
  }
}

#include "seeded_bitmap_frames.inc"

static void check_mode4_noop_and_direct_blit()
{
  for (unsigned i = 0; i < 512; ++i)
    palette_ram_converted[i] = convert_palette((0x1357 + i * 251) & 32767);
  // Fill both Mode 4 pages with distinct indices 0..255 across all 4 byte lanes.
  for (unsigned y = 0; y < 160; ++y) {
    for (unsigned x = 0; x < 240; ++x) {
      vram[y * 240 + x] = (u8)((x + y * 7) & 255);
      vram[0xa000 + y * 240 + x] = (u8)(((255 - x) + y * 13) & 255);
    }
  }
  // Ensure explicit index-0 pixels appear in every byte lane (0, 1, 2, 3) on row 4.
  vram[4 * 240 + 4] = 0;
  vram[4 * 240 + 9] = 0;
  vram[4 * 240 + 14] = 0;
  vram[4 * 240 + 19] = 0;
  memset(vram + 0x14000, 0x35, 0x200);

  for (unsigned i = 0; i < 128; ++i)
    oam_ram[i * 4] = 0x0200;
  // Priority 0 opaque OBJ (above BG2 when BG2 prio >= 1) and priority 3 opaque OBJ
  // (below BG2 when BG2 prio <= 2), plus a priority 1 semitransparent OBJ.
  oam_ram[0] = 0x0004; oam_ram[1] = 12; oam_ram[2] = 0x0200;  // prio 0, opaque
  oam_ram[4] = 0x0004; oam_ram[5] = 4;  oam_ram[6] = 0x0e00;  // prio 3, opaque (under BG2!)
  oam_ram[8] = 0x0404; oam_ram[9] = 28; oam_ram[10] = 0x0600; // prio 1, semitransparent

  write_ioreg(REG_BLDALPHA, 0x0b09);
  write_ioreg(REG_WIN0V, 0x0020);
  write_ioreg(REG_BG2PA, 256);
  write_ioreg(REG_BG2PC, 0);
  write_ioreg(REG_VCOUNT, 4);
  order_obj(4);

  // Test no-op and active BLDCNT/BLDY combinations, both pages, BG2 prio 0..3
  // (including OBJ below BG2!), aligned/unaligned windows, and odd/negative scroll.
  const unsigned bldcnts[] = {
    0x0000, // effect 0, no target 2 (even with semitransparent OBJ -> no-op!)
    0x3f40, // Star X: effect 1, zero target 1 -> no-op
    0x0054, // effect 1, target 1 set, zero target 2 -> no-op
    0x0060, // effect 1, ONLY backdrop target 1 -> no-op
    0x3460, // effect 1, ONLY backdrop target 1 + all target 2 -> still no-op!
    0x3444, // effect 1, BG2 target 1 + target 2 -> active
    0x3450, // effect 1, OBJ target 1 + target 2 -> active
    0x0400, // effect 0 + target 2 BG2 -> active for translucent OBJ
    0x0080, // effect 2, zero target 1 -> no-op
    0x00a0, // effect 2, backdrop target 1 -> active when BLDY != 0
    0x0084, // effect 2, BG2 target 1 -> active when BLDY != 0
    0x00d4, // effect 3, BG2+OBJ target 1 -> active when BLDY != 0
  };
  const unsigned winhs[] = {0x00f0, 0x01ef, 0x03e5, 0x0518, 0x0217};
  const s32 refxs[] = {0, 256, -4 * 256, 40 * 256};

  for (unsigned page : {0u, 0x10u}) {
    for (unsigned bgprio : {0u, 2u, 3u}) {
      write_ioreg(REG_BG2CNT, bgprio);
      for (unsigned mosaic : {0u, 0x22u}) {
        write_ioreg(REG_MOSAIC, mosaic);
        if (mosaic)
          write_ioreg(REG_BG2CNT, bgprio | 0x40u);
        for (unsigned bldy : {0u, 9u}) {
          write_ioreg(REG_BLDY, bldy);
          for (unsigned bldcnt : bldcnts) {
            write_ioreg(REG_BLDCNT, bldcnt);
            for (unsigned winh : winhs) {
              write_ioreg(REG_WIN0H, winh);
              write_ioreg(REG_WININ, 0x34);
              write_ioreg(REG_WINOUT, 0x24);
              for (s32 refx : refxs) {
                affine_reference_x[0] = refx;
                affine_reference_y[0] = 4 * 256;
                write_ioreg(REG_DISPCNT, 4u | page | 0x3400u);
                check_bitmap_row();
                write_ioreg(REG_DISPCNT, 4u | page | 0x1400u);
                check_bitmap_row();
              }
            }
          }
        }
      }
    }
  }
  // Out-of-bounds Y (py >= 160) must leave backdrop + OBJ intact.
  write_ioreg(REG_BG2CNT, 0);
  write_ioreg(REG_MOSAIC, 0);
  write_ioreg(REG_BLDCNT, 0x3f40);
  write_ioreg(REG_DISPCNT, 4u | 0x1400u);
  affine_reference_x[0] = 0;
  affine_reference_y[0] = 160 * 256;
  check_bitmap_row();
  // Mode 3 & Mode 5 no-op BLDCNT must still match stock exactly.
  for (unsigned m : {3u, 5u}) {
    order_obj(m);
    affine_reference_y[0] = 4 * 256;
    write_ioreg(REG_DISPCNT, m | 0x1400u);
    for (unsigned bldcnt : {0x3f40u, 0x0080u, 0x0084u, 0x3444u}) {
      write_ioreg(REG_BLDCNT, bldcnt);
      write_ioreg(REG_BLDY, 0);
      check_bitmap_row();
      write_ioreg(REG_BLDY, 7);
      check_bitmap_row();
    }
  }
}

int main() {
 for(unsigned c=0;c<32768;c++)for(unsigned y=0;y<=16;y++)for(bool up:{false,true})
  assert(effect_brightness(convert_palette(c),y,up)==bright(convert_palette(c),y,up));
 // A black direct pixel is opaque and retains flags and the previous layer.
 u32 pixel=0x456;bitmap_pixel_write<STCKCOLOR,u32,3,u16>(&pixel,0,NULL,0x600,17);
 assert(pixel==0x04561600 && bitmap_effect_colors[17]==0);
 pixel=0x456;bitmap_pixel_write<INDXCOLOR,u32,5,u16>(&pixel,0x7fff,NULL,0x400,17);
 assert(pixel==0x1400 && bitmap_effect_colors[17]==convert_palette(0x7fff));
 // Indexed zero remains transparent.
 pixel=0x456;bitmap_pixel_write<STCKCOLOR,u32,4,u8>(&pixel,0,NULL,0x600,17);assert(pixel==0x456);
 // A mode-5 window span wholly beyond the bitmap must leave its backdrop.
 u16 row[240];for(auto &c:row)c=0x1234;
 affine_reference_x[0]=affine_reference_y[0]=0;
 write_ioreg(REG_BG2PA,256);write_ioreg(REG_BG2PC,0);write_ioreg(REG_DISPCNT,5);
 render_scanline_bitmap<FULLCOLOR,u16,5,u16,160,128,BLIT,false>(185,240,row,NULL);
 for(auto c:row)assert(c==0x1234);
 check_blit_clipping(3);
 check_blit_clipping(4);
 check_spans();
 check_clipped_bitmap_spans();
 check_seeded_bitmap_frames();
 check_mode4_noop_and_direct_blit();
 puts("PASS bitmap effects: Mode 3–5 span dispatch, all 32768 colours x 17 coefficients x brighten/darken, direct flags/stack/opaque zero, indexed transparency, mosaic, affine and clipped bitmap spans");
}
