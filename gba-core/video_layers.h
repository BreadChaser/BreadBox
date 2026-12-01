/* GPL-2.0-or-later. Back-to-front order for an enabled set of GBA layers. */
#ifndef GBA_VIDEO_LAYERS_H
#define GBA_VIDEO_LAYERS_H

static inline unsigned layer_order_mask(unsigned enabled, const unsigned *priorities,
                                        unsigned object_priorities)
{
  // Each priority occupies a byte. In a tie, OBJ goes in front of BG0.
  unsigned mask = (enabled & 16) ? object_priorities : 0;
  for (unsigned bg = 0; bg < 4; ++bg)
    if (enabled & (1u << bg))
      mask |= 1u << (8 * priorities[bg] + bg + 1);
  return mask;
}

static inline unsigned emit_layer_order(unsigned mask, unsigned *order)
{
  unsigned count = 0;
  while (mask) {
    unsigned bit = 31 - __builtin_clz(mask);
    unsigned layer = bit & 7;
    order[count++] = layer ? layer - 1 : 4 + (bit >> 3);
    mask ^= 1u << bit;
  }
  return count;
}

#endif
