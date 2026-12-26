/* Compile the reference and experimental ARM paths with separate symbols. */
#include <stdint.h>
#include <string.h>
#include "harness.h"

#define CAT2(a, b) a##b
#define CAT(a, b) CAT2(a, b)
#define TU_SYM(x) CAT(TU_PREFIX, x)


/* Prefix every external symbol defined or referenced by video.cc so two TUs link cleanly */
#define gba_screen_pixels      TU_SYM(gba_screen_pixels)
#define gba_palette_generation TU_SYM(gba_palette_generation)
#define affine_reference_x     TU_SYM(affine_reference_x)
#define affine_reference_y     TU_SYM(affine_reference_y)
#define layer_order            TU_SYM(layer_order)
#define layer_count            TU_SYM(layer_count)
#define video_reset_map_pairs  TU_SYM(video_reset_map_pairs)
#define video_reload_counters  TU_SYM(video_reload_counters)
#define update_scanline        TU_SYM(update_scanline)
#define gba_cpu_config         TU_SYM(gba_cpu_config)
#define gba_stereo_admit       TU_SYM(gba_stereo_admit)
#define gba_stereo_config      TU_SYM(gba_stereo_config)
#define gba_stereo_flags       TU_SYM(gba_stereo_flags)
#define gba_stereo_valid       TU_SYM(gba_stereo_valid)
#define gba_journal_row        TU_SYM(gba_journal_row)
#define reload_timing_info     TU_SYM(reload_timing_info)
#define gba_index_frame        TU_SYM(gba_index_frame)
#define gba_index_row          TU_SYM(gba_index_row)
#define gba_index_enabled      TU_SYM(gba_index_enabled)
#define gba_journal_enabled    TU_SYM(gba_journal_enabled)
#define gba_index_raster       TU_SYM(gba_index_raster)
#define io_registers           TU_SYM(io_registers)
#define oam_ram                TU_SYM(oam_ram)
#define palette_ram_converted  TU_SYM(palette_ram_converted)
#define vram                   TU_SYM(vram)
#define reg                    TU_SYM(reg)
#define skip_next_frame        TU_SYM(skip_next_frame)
#define sprite_limit           TU_SYM(sprite_limit)
#define tile_render_layers     TU_SYM(tile_render_layers)
#define render_scanline_objs   TU_SYM(render_scanline_objs)
#define fill_line_background   TU_SYM(fill_line_background)

#include "../../gba-core/video.cc"

extern "C" {
void gba_journal_row(unsigned, int) {}
void reload_timing_info(void) {}
const GixFrame *gba_index_frame(void) { return NULL; }
int gba_index_row(unsigned, const int *, int) { return 0; }
unsigned gba_index_enabled = 0, gba_journal_enabled = 0;
void gba_index_raster(uint16_t *, uint16_t *, unsigned) {}
u16 io_registers[512], oam_ram[512], palette_ram_converted[512];
u8 vram[96 * 1024];
u32 reg[64], skip_next_frame = 0;
int sprite_limit = 1;

static void load_case(const GbaVideoCase *c) {
  memcpy(io_registers, c->io, sizeof(io_registers));
  memcpy(oam_ram, c->oam, sizeof(oam_ram));
  memcpy(palette_ram_converted, c->pal, sizeof(palette_ram_converted));
  memcpy(vram, c->vram_data, sizeof(vram));
  affine_reference_x[0] = c->affine_x[0];
  affine_reference_x[1] = c->affine_x[1];
  affine_reference_y[0] = c->affine_y[0];
  affine_reference_y[1] = c->affine_y[1];
  skip_next_frame = 0;
  sprite_limit = c->lim;
  reg[OAM_UPDATED] = 1;
  gba_cpu_config(c->cpu_blend ? 2u : 0u);
}

void TU_SYM(render_frame)(const GbaVideoCase *c, uint16_t *left_out, uint16_t *right_out,
                          unsigned start_row, unsigned end_row) {
  load_case(c);
  gba_screen_pixels = left_out;
  gba_stereo_admit(right_out != NULL && c->stereo_strength > 0);
  gba_stereo_config(right_out, c->stereo_strength);
  for (unsigned y = start_row; y < end_row; y++) {
    write_ioreg(REG_VCOUNT, (u16)y);
    update_scanline();
  }
}

void TU_SYM(render_single_row)(const GbaVideoCase *c, uint16_t *row_out,
                               unsigned start, unsigned end, unsigned enable_flags) {
  load_case(c);
  u16 dispcnt = read_ioreg(REG_DISPCNT);
  u32 mode = dispcnt & 7;
  u32 vcount = read_ioreg(REG_VCOUNT);
  order_obj(mode);
  order_layers((dispcnt >> 8) & active_layers[mode], vcount);
  render_scanline_conditional(start, end, row_out, enable_flags);
}

} /* extern "C" */
