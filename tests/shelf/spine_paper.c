/* The stock a spine is printed on (A1, spine_paper.c): a known side wins, edition and region included; a jewel case
 * takes its region's inlay; a carton takes its cover's edge within the designer's limits, else its system's paper by
 * region (warm ivory for Game Boy Advance); the same release always gets the same stock. */
#include "spine_paper.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static uint16_t rgb565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
static void hsl(uint32_t c, double *s, double *l)
{
    double r = (c >> 16) / 255.0, g = ((c >> 8) & 255) / 255.0, b = (c & 255) / 255.0;
    double hi = r > g ? r : g, lo = r < g ? r : g;
    if (b > hi) hi = b;
    if (b < lo) lo = b;
    *l = (hi + lo) / 2;
    *s = hi == lo ? 0 : (hi - lo) / (1 - fabs(2 * *l - 1));
}
static unsigned morton(unsigned x, unsigned y, unsigned stride)
{
    return (y / 8 * (stride / 8) + x / 8) * 64 | ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3));
}
enum { T = 64 };
static uint16_t thumb[T * T];
/* A cover: `edge` round the border, `centre` inside, a black platform rail down the left and a white rating box at the
 * bottom left (both left out of the vote). */
static void cover(uint16_t edge, uint16_t centre)
{
    for (unsigned y = 0; y < T; y++) for (unsigned x = 0; x < T; x++) {
        uint16_t c = x < 6 || y < 8 || x > 56 || y > 56 ? edge : centre;
        if (x < 10) c = 0x0000;
        if (x < 16 && y > 52) c = 0xffff;
        thumb[morton(x, y, T)] = c;
    }
}

int main(void)
{
    /* known sides, edition and region exact; an unlisted edition of a listed title is no match */
    assert(spine_paper(SPINE_PAPER_GBA, SPINE_REGION_US, "gba/Advance Wars (USA) (Rev 1)", 0x123456) == 0x2455a2);
    assert(spine_paper(SPINE_PAPER_GBA, SPINE_REGION_PAL, "gba/Alien Hominid (Europe) (En,Fr,De,Es,It)", 0x123456) == 0xab2271);
    assert(spine_paper(SPINE_PAPER_GBA, SPINE_REGION_US, "gba/Alien Hominid (USA)", 0x123456) == 0x123456);
    assert(spine_paper(SPINE_PAPER_GBA, SPINE_REGION_PAL, "gba/Astro Boy - Omega Factor (Europe) (En,Ja,Fr,De,Es,It)", 0) == SPINE_PAPER_IVORY);
    /* the region's inlay for a jewel case; an edition only when the release names it (Greatest Hits only in North
     * America, Platinum only in Europe) */
    assert(spine_paper(SPINE_PAPER_JEWEL, SPINE_REGION_US, "Crash Bandicoot (USA)", 0x123456) == 0x1a1a1d);
    assert(spine_paper(SPINE_PAPER_JEWEL, SPINE_REGION_US, "Crash Bandicoot (USA) (Greatest Hits)", 0) == 0x3fbf2a);
    assert(spine_paper(SPINE_PAPER_JEWEL, SPINE_REGION_US, "Crash Bandicoot (USA) (Platinum)", 0) == 0x1a1a1d);
    assert(spine_paper(SPINE_PAPER_JEWEL, SPINE_REGION_PAL, "Crash Bandicoot (Europe)", 0) == 0x1a1a1d);
    assert(spine_paper(SPINE_PAPER_JEWEL, SPINE_REGION_PAL, "Crash Bandicoot (Europe) (Greatest Hits)", 0) == 0x1a1a1d);
    assert(spine_paper(SPINE_PAPER_JEWEL, SPINE_REGION_PAL, "Tomb Raider (Europe) (Platinum)", 0) == 0xb8bcc2);
    assert(spine_paper(SPINE_PAPER_JEWEL, SPINE_REGION_JP, "Crash Bandicoot (Japan)", 0) == 0xf2f2ee);
    assert(spine_paper(SPINE_PAPER_JEWEL, SPINE_REGION_US, NULL, 0) == 0x1a1a1d);
    /* no front: the system's paper by region, the same every time; with one, a Game Boy carton takes its edge too */
    assert(spine_paper(SPINE_PAPER_GBA, SPINE_REGION_US, "gba/Some Game (USA)", 0) == 0xf3eddf);
    assert(spine_paper(SPINE_PAPER_GBA, SPINE_REGION_US, NULL, 0) == 0xf3eddf);
    assert(spine_paper(SPINE_PAPER_GB, SPINE_REGION_US, "gb/Some Game (USA)", 0) == 0xd7d4cb);
    assert(spine_paper(SPINE_PAPER_GB, SPINE_REGION_US, "gb/Some Game (USA)", 0x123456) == 0x123456);
    assert(spine_paper(SPINE_PAPER_GB, SPINE_REGION_JP, "gb/Some Game (Japan)", 0) == 0xe9e4d8);

    /* the cover's edge, not its middle, the rail or the rating (the designer's rule) */
    double s, l;
    cover(0x001f /* pure blue */, 0xf800 /* red */);
    uint32_t edge = spine_edge_stock(thumb, T, T, T);
    hsl(edge, &s, &l);   /* chromatic: S' = 0.68 (0.86 S capped), L' = 0.84 x .5 + .08 = .50 */
    assert(edge && (edge & 255) > (edge >> 16) && fabs(s - .68) < .02 && fabs(l - .50) < .02);
    assert(spine_edge_stock(thumb, T, T, T) == edge);   /* deterministic */
    cover(0xffff, 0x0000);   /* a white border: ivory */
    assert(spine_edge_stock(thumb, T, T, T) == 0xf3eddf);
    cover(0x0841, 0xffff);   /* a near-black border: charcoal */
    assert(spine_edge_stock(thumb, T, T, T) == 0x292929);
    cover(0x8410, 0x001f);   /* a mid grey stays a quiet grey */
    hsl(spine_edge_stock(thumb, T, T, T), &s, &l);
    assert(s <= .09 && l >= .46 && l <= .54);
    cover(rgb565(0x8a6a50), 0x001f);   /* a dull brown (S .27, L .43): S 0.86 x .27 = .23, L .84 x .43 + .08 = .44 */
    hsl(spine_edge_stock(thumb, T, T, T), &s, &l);
    assert(s >= .2 && s <= .27 && l >= .42 && l <= .46);
    cover(0xf81f, 0x07e0);   /* a magenta edge: lightness and saturation inside the limits */
    hsl(spine_edge_stock(thumb, T, T, T), &s, &l);
    assert(s >= .22 - .01 && s <= .68 + .01 && l >= .25 - .01 && l <= .65 + .01);
    /* no picture, or one too small to vote on */
    assert(!spine_edge_stock(NULL, T, T, T) && !spine_edge_stock(thumb, T, 4, 4) && !spine_edge_stock(thumb, 12, 8, 8));
    puts("spine paper: known sides, regional inlays, editions by name, cover-edge stock within the limits, ivory "
         "without a front: PASS");
    return 0;
}
