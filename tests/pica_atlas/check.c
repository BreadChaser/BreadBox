#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../core/plugins/gpu_pica/atlas_victim.h"

static uint32_t next(void)
{
    static uint32_t state = 1;
    state = 1664525u * state + 1013904223u;
    return state;
}

static void check(uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS])
{
    uint64_t original[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS];
    memcpy(original, priority, sizeof(original));
    int ref_x = -1, ref_y = -1;
    atlas_oldest_window(original, 2, 2, &ref_x, &ref_y);
    int anchor = atlas_oldest_2x2(priority);
    assert(ps1_atlas_search_2x2(priority) == anchor);
    assert((int16_t)anchor == ref_x && (anchor >> 16) == ref_y);
}

static void check_u32(uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS])
{
    uint64_t wide[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS];
    uint32_t copy[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS];
    for (int y = 0; y < PICA_ATLAS_CELLS; ++y)
        for (int x = 0; x < PICA_ATLAS_CELLS; ++x)
            wide[y][x] = priority[y][x] == UINT32_MAX ? UINT64_MAX : (uint64_t)priority[y][x];
    memcpy(copy, priority, sizeof(copy));
    int ref_anchor = atlas_oldest_2x2(wide);
    int ref_x = -1, ref_y = -1;
    atlas_oldest_window_u32(copy, 2, 2, &ref_x, &ref_y);
    int anchor = atlas_oldest_2x2_u32(priority);
    assert(ps1_atlas_search_2x2_u32(priority) == anchor);
    assert(anchor == ref_anchor);
    assert((int16_t)anchor == ref_x && (anchor >> 16) == ref_y);
}

int main(void)
{
    uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS] = {{0}};
    uint32_t p32[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS] = {{0}};
    check(priority);
    check_u32(p32);
    memset(priority, 0xff, sizeof(priority));
    memset(p32, 0xff, sizeof(p32));
    check(priority);
    check_u32(p32);

    /* A zero window in the last row still wins before later ties. */
    memset(priority, 0xff, sizeof(priority));
    memset(p32, 0xff, sizeof(p32));
    for (int y = PICA_ATLAS_CELLS - 2; y < PICA_ATLAS_CELLS; ++y)
        for (int x = PICA_ATLAS_CELLS - 3; x < PICA_ATLAS_CELLS; ++x) {
            priority[y][x] = 0;
            p32[y][x] = 0;
        }
    check(priority);
    check_u32(p32);

    /* Early-zero window at (0,0) and (30,30). */
    memset(p32, 0xff, sizeof(p32));
    p32[0][0] = p32[0][1] = p32[1][0] = p32[1][1] = 0;
    check_u32(p32);
    memset(p32, 0xff, sizeof(p32));
    p32[30][30] = p32[30][31] = p32[31][30] = p32[31][31] = 0;
    check_u32(p32);

    for (int n = 0; n < 10000; n++) {
        for (int y = 0; y < PICA_ATLAS_CELLS; y++)
            for (int x = 0; x < PICA_ATLAS_CELLS; x++) {
                uint32_t lru = next();
                if (n % 2)
                    lru &= 7;
                priority[y][x] = ((uint64_t)(n % 4 == 0 ? next() : next() >> 31) << 32) | lru;
                p32[y][x] = ((next() & 1u) << 31) | (lru & 0x7fffffffu);
            }
        priority[n % PICA_ATLAS_CELLS][(n / PICA_ATLAS_CELLS) % PICA_ATLAS_CELLS] = UINT64_MAX;
        p32[n % PICA_ATLAS_CELLS][(n / PICA_ATLAS_CELLS) % PICA_ATLAS_CELLS] = UINT32_MAX;
        check(priority);
        check_u32(p32);
    }
    /* Decreasing priorities exercise a new minimum at each column. */
    for (int n = 0; n < 10; ++n) {
        for (int y = 0; y < PICA_ATLAS_CELLS; ++y)
            for (int x = 0; x < PICA_ATLAS_CELLS; ++x) {
                priority[y][x] = (uint64_t)(1024 - y * PICA_ATLAS_CELLS - x) << n;
                p32[y][x] = (uint32_t)(1024 - y * PICA_ATLAS_CELLS - x) << n;
            }
        check(priority);
        check_u32(p32);
    }
    puts("PICA atlas: 20028 exact 64-bit and 32-bit 2x2 victim comparisons");
}
