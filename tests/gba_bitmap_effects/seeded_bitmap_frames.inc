/* SPDX-License-Identifier: GPL-2.0-or-later */

struct BitmapFrameRandom {
  uint64_t state;

  uint32_t next()
  {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (uint32_t)(state >> 16);
  }

  uint32_t pick(std::initializer_list<uint32_t> values)
  {
    return values.begin()[next() % values.size()];
  }
};

static void seed_bitmap_memory(BitmapFrameRandom &random)
{
  for (auto &color : palette_ram_converted)
    color = convert_palette(random.next() & 0x7fff);
  for (unsigned i = 0; i < sizeof(vram); ++i) {
    const unsigned sparsity = i < 0x14000 ? 3 : 4;
    vram[i] = random.next() % sparsity ? random.next() & 0xff : 0;
  }
  memset(io_registers, 0, sizeof(io_registers));
  memset(reg, 0, sizeof(reg));

  const unsigned density = random.pick({0, 1, 2, 3, 8});
  for (unsigned i = 0; i < 128; ++i) {
    unsigned y = random.next() % 160;
    unsigned x = random.next() % 240;
    unsigned kind = random.next() % 40 < density ? random.pick({0x400, 0x400, 0x800}) : 0;
    unsigned shape = random.next() % 3;
    bool affine = random.next() % 4 == 0;
    bool disabled_or_double = random.next() % 8 == 0;

    oam_ram[i * 4] = y | kind | (shape << 14) | (affine ? 0x100 : 0);
    if (disabled_or_double || (!affine && random.next() % 6 == 0))
      oam_ram[i * 4] |= 0x200;
    oam_ram[i * 4 + 1] = x | (random.next() % 3 == 0 ? 0x1000 : 0)
                           | ((random.next() % 4) << 14);
    oam_ram[i * 4 + 2] = (512 + random.next() % 64) | ((random.next() % 4) << 10)
                          | ((random.next() % 16) << 12);
  }
  for (unsigned i = 0; i < 32; ++i) {
    oam_ram[i * 16 + 3] = random.pick({256, 0, 0xff00, 181, 100});
    oam_ram[i * 16 + 7] = random.pick({0, 256, 181});
    oam_ram[i * 16 + 11] = random.pick({0, 0xff4b, 181});
    oam_ram[i * 16 + 15] = random.pick({256, 181, 128});
  }
  ++gba_palette_generation;
}

struct BitmapLineRegisters {
  unsigned mode, page, windows;
  unsigned bg2cnt, mosaic, bldcnt, bldalpha, bldy;
  unsigned pa, pc, win0h, win0v, win1h, win1v, winin, winout;
  int refx, refy;

  void change(BitmapFrameRandom &random)
  {
    mode = random.pick({4, 4, 4, 4, 4, 4, 3, 5});
    page = random.pick({0, 16});
    windows = random.pick({0, 0, 0x2000, 0x4000, 0x6000, 0x8000, 0xa000, 0xc000, 0xe000});
    bg2cnt = random.next() & 0xffff;
    mosaic = random.pick({0, 0, 1, 3, 15, 0x22, 0xff, random.next() & 0xffff});
    bldcnt = random.pick({random.next() & 0x3fff, random.next() & 0x3fff,
                          0x3f44, 0x3f84, 0x3fc4, 0, 0});
    bldalpha = random.pick({random.next() & 0x1f1f, 0x1f1f, 0x0810, 0x0010, 0x0f08});
    bldy = random.next() % 32;
    pa = random.pick({256, 256, 256, 255, 257, 0, 128, 512, 181, 0xff00, 0xffff, 64, 1,
                     random.next() & 0xffff});
    pc = random.pick({0, 0, 0, 0, 181, 0xff4b, 256, 1, random.next() & 0xffff});
    refx = (int32_t)random.pick({0, 0, 0, (uint32_t)(-20 * 256), 100 * 256,
                              random.next() % (240 * 256),
                              (uint32_t)-(int)(random.next() % (240 * 256))});
    refy = (int32_t)random.pick({0, 0, random.next() % (160 * 256),
                              (uint32_t)-(int)(random.next() % (160 * 256)),
                              159 * 256, 160 * 256});
    win0h = (random.next() % 241) << 8 | (random.next() % 241);
    win1h = (random.next() % 241) << 8 | (random.next() % 241);
    win0v = (random.next() % 161) << 8 | (random.next() % 161);
    win1v = (random.next() % 161) << 8 | (random.next() % 161);
    winin = random.next() & 0x3f3f;
    winout = random.next() & 0x3f3f;
    if (random.next() % 3 == 0)
      winin = winout = 0x3f3f;
  }

  void latch(BitmapFrameRandom &random, unsigned line) const
  {
    unsigned display = mode | page | windows | (random.next() % 2 ? 0x40 : 0);
    if (random.next() % 10)
      display |= 0x0400;
    if (random.next() % 10)
      display |= 0x1000;
    write_ioreg(REG_DISPCNT, display);
    write_ioreg(REG_BG2CNT, bg2cnt);
    write_ioreg(REG_MOSAIC, mosaic);
    write_ioreg(REG_BLDCNT, bldcnt);
    write_ioreg(REG_BLDALPHA, bldalpha);
    write_ioreg(REG_BLDY, bldy);
    write_ioreg(REG_BG2PA, pa);
    write_ioreg(REG_BG2PC, pc);
    write_ioreg(REG_WIN0H, win0h);
    write_ioreg(REG_WIN0V, win0v);
    write_ioreg(REG_WIN1H, win1h);
    write_ioreg(REG_WIN1V, win1v);
    write_ioreg(REG_WININ, winin);
    write_ioreg(REG_WINOUT, winout);
    write_ioreg(REG_VCOUNT, line);
    affine_reference_x[0] = refx;
    affine_reference_y[0] = refy;
  }
};

static void render_seeded_bitmap_frame(uint64_t seed, bool fast, u16 *pixels)
{
  BitmapFrameRandom random{seed * 0x9e3779b97f4a7c15ull};
  BitmapLineRegisters registers{};
  bb_bitmap_host_test_fast = fast;
  gba_screen_pixels = pixels;
  gba_cpu_config(23);
  seed_bitmap_memory(random);
  for (unsigned line = 0; line < 160; ++line) {
    if (line == 0 || random.next() % 12 == 0) {
      registers.change(random);
      reg[OAM_UPDATED] = line == 0 || random.next() % 6 == 0;
      if (random.next() % 8 == 0) {
        for (unsigned i = 0; i < 16; ++i)
          palette_ram_converted[random.next() % 512] = convert_palette(random.next() & 0x7fff);
        for (unsigned i = 0; i < 6; ++i)
          oam_ram[(random.next() % 128) * 4] = random.next() & 0xfeff;
        reg[OAM_UPDATED] = 1;
      }
    }
    registers.latch(random, line);
    update_scanline();
  }
}

static void check_seeded_bitmap_frames()
{
  // The OBJ-window pass can use rows beyond the visible output as scratch.
  static u16 stock[162 * GBA_SCREEN_PITCH], fast[162 * GBA_SCREEN_PITCH];
  const unsigned frames = 400;
  for (unsigned seed = 1; seed <= frames; ++seed) {
    memset(stock, 0, sizeof(stock));
    memset(fast, 0, sizeof(fast));
    render_seeded_bitmap_frame(seed, false, stock);
    render_seeded_bitmap_frame(seed, true, fast);
    for (unsigned row = 0; row < 160; ++row) {
      for (unsigned x = 0; x < 240; ++x) {
        unsigned pixel = row * GBA_SCREEN_PITCH + x;
        if (stock[pixel] != fast[pixel]) {
          fprintf(stderr, "Bitmap seed %u, pixel (%u,%u): stock %04x, fast %04x\n",
                  seed, x, row, stock[pixel], fast[pixel]);
          abort();
        }
      }
    }
  }
  puts("PASS 400 seeded bitmap frames with mid-frame register, palette and OAM changes");
}
