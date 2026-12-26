/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A bitmap with no effective blend can expand directly into the line. */
  const bool active_effect =
    (effect == 1 && (bldcnt & 0x14u) && (bldcnt & 0x3400u)) ||
    (effect >= 2 && (bldcnt & 0x34u) && (read_ioreg(REG_BLDY) & 0x1fu));
  const bool active_translucent =
    translucent && (enable_flags & 0x10u) && (bldcnt & 0x3400u);
  if (!active_effect && !active_translucent) {
    if (mode == 4 && (enable_flags & 4u) && layer_count && !(layer_order[0] & 4u) &&
        read_ioreg(REG_BG2PA) == 256 && !read_ioreg(REG_BG2PC) &&
        !((read_ioreg(REG_BG2CNT) & 0x40u) && (read_ioreg(REG_MOSAIC) & 0xffu))) {
      const s32 sy = affine_reference_y[0];
      const s32 sx = affine_reference_x[0] + (s32)(start * 256u);
      const u32 py = (u32)(sy >> 8);
      if (py < 160u && sx >= 0 && start < end) {
        const u32 px = (u32)(sx >> 8);
        const u32 count = end - start;
        if (px + count <= 240u) {
          const u8 *src = &vram[((dispcnt & 0x10u) ? 0xa000u : 0u) + py * 240u + px];
          u16 *dst = scanline + start;
          const u16 *pal = palette_ram_converted;
          u32 n = count;
          while (n && (((uintptr_t)src | (uintptr_t)dst) & 3u)) {
            *dst++ = pal[*src++];
            n--;
          }
#if defined(__arm__) && !defined(__thumb__) && defined(__ARM_ARCH_6K__)
          if (n >= 4u) {
            u32 quads = n >> 2;
            n &= 3u;
            u32 w, t0, t1, p0, p1;
            const u32 mask = 0x1feu;
            asm volatile(
              "1:\n\t"
              "ldr %[w], [%[src]], #4\n\t"
              "and %[t0], %[mask], %[w], lsl #1\n\t"
              "and %[t1], %[mask], %[w], lsr #7\n\t"
              "ldrh %[p0], [%[pal], %[t0]]\n\t"
              "ldrh %[p1], [%[pal], %[t1]]\n\t"
              "and %[t0], %[mask], %[w], lsr #15\n\t"
              "pkhbt %[p0], %[p0], %[p1], lsl #16\n\t"
              "and %[t1], %[mask], %[w], lsr #23\n\t"
              "ldrh %[p1], [%[pal], %[t0]]\n\t"
              "ldrh %[t0], [%[pal], %[t1]]\n\t"
              "str %[p0], [%[dst]], #4\n\t"
              "pkhbt %[p1], %[p1], %[t0], lsl #16\n\t"
              "subs %[q], %[q], #1\n\t"
              "str %[p1], [%[dst]], #4\n\t"
              "bne 1b\n\t"
              : [src] "+r"(src), [dst] "+r"(dst), [q] "+r"(quads),
                [w] "=&r"(w), [t0] "=&r"(t0), [t1] "=&r"(t1),
                [p0] "=&r"(p0), [p1] "=&r"(p1)
              : [pal] "r"(pal), [mask] "r"(mask)
              : "cc", "memory");
          }
#else
          while (n >= 4u) {
            u32 w;
            memcpy(&w, src, 4);
            u32 p01 = (u32)pal[w & 0xffu] | ((u32)pal[(w >> 8) & 0xffu] << 16);
            u32 p23 = (u32)pal[(w >> 16) & 0xffu] | ((u32)pal[w >> 24] << 16);
            memcpy(dst, &p01, 4);
            memcpy(dst + 2, &p23, 4);
            src += 4;
            dst += 4;
            n -= 4;
          }
#endif
          while (n--)
            *dst++ = pal[*src++];
          if (enable_flags & 0x10u) {
            const u16 *obj_pal = &palette_ram_converted[0x100];
            for (unsigned i = 1; i < layer_count; ++i)
              render_scanline_objs<u16, FULLCOLOR>(layer_order[i] & 3u, start, end, scanline, obj_pal);
          }
          return;
        }
      }
    }
    render_bitmap_effects(start, end, scanline, translucent ? enable_flags : (enable_flags & ~0x20u));
    return;
  }
