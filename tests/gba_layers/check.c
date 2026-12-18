#include <assert.h>
#include <stdio.h>
#include "../../gba-core/video_layers.h"

int main(void)
{
    unsigned cases = 0;
    for (unsigned priorities = 0; priorities < 256; ++priorities) {
        const unsigned bg[] = {
            priorities & 3, (priorities >> 2) & 3,
            (priorities >> 4) & 3, priorities >> 6,
        };
        for (unsigned enabled = 0; enabled < 32; ++enabled) {
            for (unsigned objects = 0; objects < 16; ++objects) {
                unsigned mask = 0, actual[8], count = 0;
                for (unsigned p = 0; p < 4; ++p)
                    mask |= ((objects >> p) & 1) << (p * 8);
                unsigned actual_count = emit_layer_order(layer_order_mask(enabled, bg, mask), actual);
                for (int p = 3; p >= 0; --p) {
                    for (int layer = 3; layer >= 0; --layer)
                        if ((enabled & (1u << layer)) && bg[layer] == (unsigned)p) {
                            assert(count < actual_count);
                            assert(actual[count++] == (unsigned)layer);
                        }
                    if ((enabled & 16) && (objects & (1u << p))) {
                        assert(count < actual_count);
                        assert(actual[count++] == (unsigned)p + 4);
                    }
                }
                assert(actual_count == count);
                ++cases;
            }
        }
    }
    printf("GBA layer ordering: %u masks and priority combinations\n", cases);
}
