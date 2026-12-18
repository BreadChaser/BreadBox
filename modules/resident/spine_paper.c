/* The stock a spine is printed on (owner's pick A1, 2026-11-28; MATERIAL-AND-COLOUR.md): the side the real retail box
 * has. A release with a known side gets that side; a jewel case gets its region's inlay; a carton takes the colour
 * of its own cover's edges (the designer's rule), until its cover is there its system's paper by region (warm ivory
 * for Game Boy Advance). Menu thread (shelf_scene_spines.c). Host-tested in tests/shelf/spine_paper.c.
 * Compiled into boot-loaded resident.bbm on 3DS and included directly by app/ui/spine_paper.c on host. */
#include "spine_paper.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#ifdef __arm__
#include "mod_libc.h"
#else
#include <string.h>
#endif
#define SPINE_CODE
#define SPINE_CONST
#define SPINE_PUB(fn) mod_##fn
#else
#include "cold_code.h"
#include <string.h>
#define SPINE_CODE BB_MENU_CODE
#define SPINE_CONST BB_MENU_TEXT_CONST
#define SPINE_PUB(fn) fn
#endif

/* Sides matched by eye from region-matched box references (MATERIAL-AND-COLOUR.md "Stock evidence"): only a release
 * named exactly, edition included, claims one. */
static const struct { char release[60]; uint32_t ink; } known_sides[] SPINE_CONST = {
    {"gba/4 Games on One Game Pak (Nicktoons) (USA)", 0xf3eddf},
    {"gba/Activision Anthology (USA)", 0x17191c},
    {"gba/Advance Guardian Heroes (USA)", 0x3150a0},
    {"gba/Advance Wars (USA)", 0x2455a2},
    {"gba/Advance Wars (USA) (Rev 1)", 0x2455a2},
    {"gba/Advance Wars 2 - Black Hole Rising (USA)", 0x9b5127},
    {"gba/Alien Hominid (Europe) (En,Fr,De,Es,It)", 0xab2271},
    {"gba/Astro Boy - Omega Factor (USA) (En,Ja,Fr,De,Es,It)", 0x2754ad},
    {"gba/Avatar - The Last Airbender (USA)", 0xcf794c},
};

/* The papers without a known side (MATERIAL-AND-COLOUR.md, regional decision table): a dark inlay in North America
 * and Europe (Greatest Hits green or Platinum silver only when the release names that edition), white card in Japan;
 * a carton without a front gets warm ivory (Game Boy Advance), warm-grey uncoated paper (Game Boy, North America /
 * Europe) or natural light stock (Game Boy, Japan). */
enum { PAPER_PS1_DARK = SPINE_PAPER_INLAY, PAPER_PS1_JAPAN = 0xf2f2ee, PAPER_PS1_PLATINUM = 0xb8bcc2, PAPER_PS1_HITS = 0x3fbf2a,
       PAPER_GBA = SPINE_PAPER_IVORY, PAPER_GB = 0xd7d4cb, PAPER_GB_JAPAN = 0xe9e4d8, PAPER_CHARCOAL = 0x292929 };

SPINE_CODE uint32_t SPINE_PUB(spine_paper)(int family, int region, const char *release, uint32_t cover_edge)
{
    for (unsigned i = 0; release && i < sizeof(known_sides) / sizeof(*known_sides); i++)
        if (!strcmp(release, known_sides[i].release))
            return known_sides[i].ink;
    if (family == SPINE_PAPER_JEWEL) {
        if (region == SPINE_REGION_JP) return PAPER_PS1_JAPAN;
        if (release && region == SPINE_REGION_PAL && strstr(release, "(Platinum)")) return PAPER_PS1_PLATINUM;
        if (release && region == SPINE_REGION_US && strstr(release, "(Greatest Hits)")) return PAPER_PS1_HITS;
        return PAPER_PS1_DARK;
    }
    if (cover_edge) return cover_edge;   /* a carton: its own cover's edge (MATERIAL-AND-COLOUR.md regional table) */
    if (family == SPINE_PAPER_GBA) return PAPER_GBA;
    return region == SPINE_REGION_JP ? PAPER_GB_JAPAN : PAPER_GB;
}

SPINE_CODE static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
SPINE_CODE static float hue_part(float p, float q, float t)
{
    if (t < 0) t += 1;
    if (t > 1) t -= 1;
    return t < 1.f / 6 ? p + (q - p) * 6 * t : t < .5f ? q : t < 2.f / 3 ? p + (q - p) * (2.f / 3 - t) * 6 : p;
}
/* The cover-edge paper (the designer's rule): neutral edges become charcoal, ivory or a quiet grey; coloured ones keep
 * their hue with saturation 0.86 S in 0.22-0.68 and lightness 0.84 L + 0.08 in 0.25-0.65. */
SPINE_CODE static uint32_t paper_of(int r8, int g8, int b8)
{
    float r = r8 / 255.f, g = g8 / 255.f, b = b8 / 255.f;
    float hi = r > g ? (r > b ? r : b) : (g > b ? g : b), lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
    float l = (hi + lo) / 2, d = hi - lo, s = d == 0 ? 0 : d / (1 - (2 * l - 1 > 0 ? 2 * l - 1 : 1 - 2 * l)), h = 0;
    if (d > 0) h = hi == r ? (g - b) / d + (g < b ? 6 : 0) : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
    h /= 6;
    if (s < .12f || l <= .07f || l >= .93f) {
        if (l < .13f) return PAPER_CHARCOAL;
        if (l > .81f) return PAPER_GBA;
        s = s > .08f ? .08f : s;
        l = clampf(l, .28f, .72f);
    } else {
        s = clampf(.86f * s, .22f, .68f);
        l = clampf(.84f * l + .08f, .25f, .65f);
    }
    float q = l < .5f ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    int out[3] = {(int)(hue_part(p, q, h + 1.f / 3) * 255 + .5f), (int)(hue_part(p, q, h) * 255 + .5f), (int)(hue_part(p, q, h - 1.f / 3) * 255 + .5f)};
    return (uint32_t)out[0] << 16 | (uint32_t)out[1] << 8 | (uint32_t)out[2];
}

/* The colour of a cover's illustrated edges: the front (the 64 px thumbnail, Morton tiled RGB565, its picture
 * width x height) seen as 100 x 100; the inclusive rectangles (34,5)-(88,9), (88,18)-(94,76), (34,84)-(75,89) clear of
 * the platform rail, the rating and the maker's mark; RGB bins of 32, ties to the lowest bin (R, then G, then B); the
 * median of each component in the winning bin; then paper_of. 0: no front. */
SPINE_CODE uint32_t SPINE_PUB(spine_edge_stock)(const uint16_t *tiled, int stride, int width, int height)
{
    if (!tiled || stride < 8 || stride % 8 || width < 8 || width > stride || height < 8) return 0;
    static const struct { unsigned char x0, y0, x1, y1; } rect[] = {{34, 5, 88, 9}, {88, 18, 94, 76}, {34, 84, 75, 89}};
    unsigned short count[512] = {0}, seen[3][256];   /* 2.5 KB of stack; no zeroed state */
    int best = -1;
    for (int pass = 0; pass < 2; pass++) {   /* the vote, then the medians of the winning bin */
        unsigned members = 0;
        if (pass) memset(seen, 0, sizeof(seen));
        for (unsigned e = 0; e < sizeof(rect) / sizeof(*rect); e++)
            for (int Y = rect[e].y0; Y <= rect[e].y1; Y++) for (int X = rect[e].x0; X <= rect[e].x1; X++) {
                unsigned x = (unsigned)(width * X / 100), y = (unsigned)(height * Y / 100);
                uint16_t c = tiled[(y / 8 * (stride / 8) + x / 8) * 64 |
                                   ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3))];
                int r = (c >> 11) * 255 / 31, g = ((c >> 5) & 63) * 255 / 63, b = (c & 31) * 255 / 31;
                int bin = (r >> 5) << 6 | (g >> 5) << 3 | (b >> 5);
                if (!pass) count[bin]++;
                else if (bin == best) { seen[0][r]++; seen[1][g]++; seen[2][b]++; members++; }
            }
        if (!pass) {
            for (int i = 0; i < 512; i++) if (best < 0 || count[i] > count[best]) best = i;
            continue;
        }
        int median[3];
        for (int ch = 0; ch < 3; ch++) {
            unsigned run = 0, half = (members + 1) / 2;
            int v = 0;
            while (v < 255 && (run += seen[ch][v]) < half) v++;
            median[ch] = v;
        }
        uint32_t out = paper_of(median[0], median[1], median[2]);
        return out ? out : 1;
    }
    return 0;
}
