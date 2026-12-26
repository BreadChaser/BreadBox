/* Host regressions for polygon coordinate overflow and held-frame lifetime. */
#include "plugins/gpulib/gpu.h"
#include "plugins/gpulib/psx3d_frameskip.h"
#include "frontend/plugin_lib.h"
#include "plugins/gpu_pica/gpu_pica.h"
#include "plugins/gpu_pica/gpu_pica_debug.h"
#define PICA_ATLAS_VICTIM_INTERFACE_ONLY
#include "plugins/gpu_pica/atlas_victim.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int psx3d_skipgate = 1;
struct psx_gpu gpu;
psx3d_skip_state psx3d_skip;
unsigned sim_c3d_draws;
static uint16_t vram[1024 * 512];
static unsigned atlas_searches;

int __real_ps1_atlas_search_2x2(const uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS]);
int __wrap_ps1_atlas_search_2x2(const uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS])
{
    ++atlas_searches;
    return __real_ps1_atlas_search_2x2(priority);
}
int __real_ps1_atlas_search_2x2_u32(const uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS]);
int __wrap_ps1_atlas_search_2x2_u32(const uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS])
{
    ++atlas_searches;
    return __real_ps1_atlas_search_2x2_u32(priority);
}
void pica_flip(void);
void pica_readback_rect(int x,int y,int w,int h);
void pica_drop_fills(void);
void pica_settle_rect(int x,int y,int w,int h);

static void movie_mode(int a,int b,int c,int d,int e) { (void)a;(void)b;(void)c;(void)d;(void)e; }
static void movie_flip(const void *a,int b,int c,int d,int e,int f,int g,int h)
{ (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h; }
static u32 xy(int x, int y) { return (u16)x | ((u32)(u16)y << 16); }
static void commands(u32 *p, int n)
{
    u32 ex[8] = {0}; int sum=0, last=0, cmd=0;
    assert(renderer_do_cmd_list(p,n,ex,&sum,&last,&cmd)==n);
}
static void area(int x, int y, int right, int bottom, int ox, int oy)
{
    u32 p[]={0xe3000000u|x|(y<<10),0xe4000000u|(right-1)|((bottom-1)<<10),
        0xe5000000u|(ox&2047)|((oy&2047)<<11)};
    commands(p,3);
}
static void clear(void)
{
    u32 p[]={0x02000000,0,xy(1023,511),0x02000000,xy(0,511),xy(1023,1)};
    commands(p,6);
}
static void triangle(int x0,int y0,int x1,int y1,int x2,int y2)
{
    u32 p[]={0x200000ff,xy(x0,y0),xy(x1,y1),xy(x2,y2)};
    commands(p,4);
}
extern void (*pica_open_frame)(void);
static void open_frame(void) { pica_frame_started(); }
static void finish_frame(void)
{
    // Match the frontend's submission boundary. Delayed atlas checks must
    // finish before pica_game_end releases the current game's textures.
    C3D_FrameEnd(0);
    pica_frame_ended();
}
static void pixel(int x,int y,bool red)
{
    renderer_flush_queues();
    assert(((sim_target_pixel(x,y)>>11)!=0)==red);
}

static void atlas_sprite(unsigned index)
{
    unsigned clut = (128 + index) * 64 + 16;
    u32 p[] = {0x65000000, xy(512, 100), clut << 16, xy(64, 64)};
    commands(p, 4);
}

static void atlas_sample(unsigned index)
{
    atlas_sprite(index);
    renderer_flush_queues();
    unsigned expected = ((index & 31) << 11) | ((index >> 5) << 6) | 2;
    assert(sim_target_pixel(516, 104) == expected);
}

static void atlas_counts(unsigned decoded, unsigned evicted)
{
    char stats[2048];
    unsigned got_decoded, got_evicted;
    pica_stats(stats, sizeof(stats));
    const char *counts = strstr(stats, " batches ");
    assert(counts && sscanf(counts, " batches %*u prims %u tile decodes (%u evictions",
        &got_decoded, &got_evicted) == 2);
    assert(got_decoded == decoded && got_evicted == evicted);
}

static void atlas_refill(void)
{
    enum { RESIDENT = 255, VICTIM = 45 };
    memset(vram, 0, sizeof(vram));
    for (unsigned index = 0; index <= RESIDENT; index++)
        vram[(128 + index) * 1024 + 256] = 0x0400 | index;
    renderer_update_caches(0, 0, 1024, 512, 1);
    pica_frame_started();
    area(0, 0, 1024, 512, 0, 0);
    u32 page = 0xe1000000;
    commands(&page, 1);
    for (unsigned index = 0; index < RESIDENT; index++)
        atlas_sprite(index);
    renderer_flush_queues();
    atlas_counts(RESIDENT * 4, 0);

    // The reserved bottom-right cell rules out a 256th free 2x2 rectangle.
    // Refresh the older entries so the victim lies at cell (26, 4), which
    // exercises both halves of the packed position in the production caller.
    for (unsigned index = 0; index < VICTIM; index++)
        atlas_sprite(index);
    atlas_sample(RESIDENT);
    atlas_counts(4, 1);
    atlas_sample(VICTIM + 1);
    atlas_sample(0);
    atlas_counts(0, 0);
    atlas_sample(VICTIM);
    atlas_counts(4, 1);
    finish_frame();
    puts("PICA atlas refill: full 2x2 eviction and rendered colors: PASS");
}

static void set_texpage(unsigned depth, unsigned px, unsigned py)
{
    u32 e1 = 0xe1000000u | (px & 15) | ((py & 1) << 4) | ((depth & 3) << 7);
    commands(&e1, 1);
}

static u16 ps1_rgb555(int r, int g, int b)
{
    return (u16)((r & 31) | ((g & 31) << 5) | ((b & 31) << 10));
}

static u16 gpu_rgb5551(int r, int g, int b)
{
    return (u16)(((r & 31) << 11) | ((g & 31) << 6) | ((b & 31) << 1));
}

static void draw_sprite64(int dx, int dy, unsigned clut_x16, unsigned clut_y)
{
    unsigned clut = (clut_y << 6) | (clut_x16 & 63);
    /* GP0 0x65: raw textured rectangle */
    u32 p[] = { 0x65000000u, xy(dx, dy), clut << 16, xy(64, 64) };
    commands(p, 4);
}

static void fill_atlas_255(void)
{
    /* Put 255 distinct CLUTs at rows 256..510, x=256 (clut_x16=16), page 0 (0,0) 4bpp */
    for (unsigned i = 0; i < 255; i++)
        vram[(256 + i) * 1024 + 256] = ps1_rgb555(1 + (i & 30), (i >> 5) & 31, 5);
    renderer_update_caches(256, 256, 16, 255, 0);
    set_texpage(0, 0, 0);
    for (unsigned i = 0; i < 255; i++)
        draw_sprite64(512, 100, 16, 256 + i);
    renderer_flush_queues();
}

static void churn_atlas(unsigned count, unsigned base_clut_y)
{
    set_texpage(0, 0, 0);
    for (unsigned i = 0; i < count; i++) {
        unsigned cy = base_clut_y + i;
        vram[cy * 1024 + 272] = ps1_rgb555(20, i & 31, 15);
        renderer_update_caches(272, cy, 16, 1, 0);
        draw_sprite64(512, 100, 17, cy);
    }
    renderer_flush_queues();
}

static void atlas_texture_changes(bool rtt_new_mode)
{
    extern int pica_debug;
    unsigned searches_before = atlas_searches;
    memset(vram, 0, sizeof(vram));
    pica_debug = rtt_new_mode ? PICA_DEBUG_RTT_NEW : PICA_DEBUG_RTT_OLD;
    renderer_update_caches(0, 0, 1024, 512, 1);
    pica_frame_started();
    area(0, 0, 1024, 512, 0, 0);

    // Change a live palette before the frame ends, with free cells
    // available. Both generations must survive their queued draws.
    vram[256 * 1024 + 256] = ps1_rgb555(31, 0, 0);
    renderer_update_caches(256, 256, 16, 1, 0);
    set_texpage(0, 0, 0);
    draw_sprite64(600, 0, 16, 256);
    vram[256 * 1024 + 256] = ps1_rgb555(0, 31, 0);
    renderer_update_caches(256, 256, 16, 1, 0);
    draw_sprite64(700, 0, 16, 256);
    renderer_flush_queues();
    assert(sim_target_pixel(604, 4) == gpu_rgb5551(31, 0, 0));
    assert(sim_target_pixel(704, 4) == gpu_rgb5551(0, 31, 0));

    /* Fill all 255 2x2 slots of the 32x32 atlas (only plain at (31,31) remains). */
    fill_atlas_255();

    /* Partial VRAM overwrite inside a cached 64x64 4bpp texture. */
    /* Page 1 (vx=64..127, vy=0..255), CLUT at (x=288, y=256) => clut_x16=18, y=256.
     * Index 1 = red (31,0,0), index 2 = green (0,31,0). */
    vram[256 * 1024 + 288 + 1] = ps1_rgb555(31, 0, 0);
    vram[256 * 1024 + 288 + 2] = ps1_rgb555(0, 31, 0);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 16; x++)
            vram[y * 1024 + 64 + x] = 0x1111; /* all 64x64 texels = index 1 (red) */
    renderer_update_caches(64, 0, 16, 64, 0);
    renderer_update_caches(288, 256, 16, 1, 0);
    set_texpage(0, 1, 0);
    draw_sprite64(600, 0, 18, 256);
    renderer_flush_queues();
    assert(sim_target_pixel(600 + 4, 4) == gpu_rgb5551(31, 0, 0));
    assert(sim_target_pixel(600 + 40, 40) == gpu_rgb5551(31, 0, 0));

    /* Trigger 2x2 evictions so our entry sits alongside freshly evicted neighbors */
    churn_atlas(4, 260);

    /* Partial overwrite: ONLY pixels u=36..43, v=36..43 (bottom-right 32x32 tile!) -> index 2 (green) */
    for (int y = 36; y < 44; y++)
        for (int x = 9; x < 11; x++)
            vram[y * 1024 + 64 + x] = 0x2222;
    renderer_update_caches(64 + 9, 36, 2, 8, 0);
    set_texpage(0, 1, 0);
    draw_sprite64(600, 0, 18, 256);
    renderer_flush_queues();
    assert(sim_target_pixel(600 + 4, 4) == gpu_rgb5551(31, 0, 0));
    assert(sim_target_pixel(600 + 40, 40) == gpu_rgb5551(0, 31, 0));

    /* Palette animation with unchanged texels. */
    churn_atlas(4, 270);
    vram[256 * 1024 + 288 + 1] = ps1_rgb555(0, 0, 31); /* blue */
    renderer_update_caches(288, 256, 16, 1, 0);
    set_texpage(0, 1, 0);
    draw_sprite64(600, 0, 18, 256);
    renderer_flush_queues();
    assert(sim_target_pixel(600 + 4, 4) == gpu_rgb5551(0, 0, 31));
    assert(sim_target_pixel(600 + 40, 40) == gpu_rgb5551(0, 31, 0));

    /* Render to page 2 and sample it as a 15bpp texture. */
    /* Page 2 = vx 128..191, vy 0..63. Draw solid magenta (r=31,g=0,b=31) -> GP0 0x60 BBGGRR = 0xff00ff */
    {
        u32 rtt1[] = { 0x60ff00ffu, xy(128, 0), xy(64, 64) };
        commands(rtt1, 3);
    }
    set_texpage(2, 2, 0); /* 15bpp, page 2 */
    draw_sprite64(600, 80, 0, 0);
    renderer_flush_queues();
    assert(sim_target_pixel(600 + 16, 80 + 16) == gpu_rgb5551(31, 0, 31));

    churn_atlas(4, 280);
    /* Second GPU render into page 2: solid yellow (r=31,g=31,b=0) -> 0x00ffff */
    {
        u32 rtt2[] = { 0x6000ffffu, xy(128, 0), xy(64, 64) };
        commands(rtt2, 3);
    }
    set_texpage(2, 2, 0);
    draw_sprite64(600, 80, 0, 0);
    renderer_flush_queues();
    assert(sim_target_pixel(600 + 16, 80 + 16) == gpu_rgb5551(31, 31, 0));
    char stats[2048];
    pica_stats(stats, sizeof(stats));
    assert(strstr(stats, rtt_new_mode ? "rtt new" : "rtt old"));

    /* Overwrite a cached page with a 16-bit VRAM upload. */
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            vram[y * 1024 + 192 + x] = ps1_rgb555(10, 20, 30);
    renderer_update_caches(192, 0, 64, 64, 0);
    set_texpage(2, 3, 0); /* page 3 (vx=192..255), 15bpp */
    draw_sprite64(600, 160, 0, 0);
    renderer_flush_queues();
    assert(sim_target_pixel(600 + 20, 160 + 20) == gpu_rgb5551(10, 20, 30));

    churn_atlas(4, 290);
    /* New movie frame upload over page 3 */
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            vram[y * 1024 + 192 + x] = ps1_rgb555(28, 12, 4);
    renderer_update_caches(192, 0, 64, 64, 0);
    set_texpage(2, 3, 0);
    draw_sprite64(600, 160, 0, 0);
    renderer_flush_queues();
    assert(sim_target_pixel(600 + 20, 160 + 20) == gpu_rgb5551(28, 12, 4));

    /* Reuse the same texture page across all three depths. */
    /* Page 4 (vx=256..319, vy=0..63). Put word 0x0503 everywhere:
     *   4bpp texel 0 -> index 3 (CLUT4[3] = (31,15,0))
     *   8bpp texel 0 -> index 3 (CLUT8[3] = (0,15,31))
     *   15bpp texel  -> raw 0x0503 = r=3, g=8, b=1 */
    vram[258 * 1024 + 320 + 3] = ps1_rgb555(31, 15, 0); /* CLUT4 at x=320 (20*16), y=258 */
    vram[259 * 1024 + 320 + 3] = ps1_rgb555(0, 15, 31); /* CLUT8 at x=320 (20*16), y=259 */
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            vram[y * 1024 + 256 + x] = 0x0503;
    renderer_update_caches(256, 0, 64, 64, 0);
    renderer_update_caches(320, 258, 256, 2, 0);

    set_texpage(0, 4, 0); draw_sprite64(700, 0, 20, 258);
    set_texpage(1, 4, 0); draw_sprite64(700, 80, 20, 259);
    set_texpage(2, 4, 0); draw_sprite64(700, 160, 0, 0);
    renderer_flush_queues();
    assert(sim_target_pixel(700 + 4, 4) == gpu_rgb5551(31, 15, 0));
    assert(sim_target_pixel(700 + 4, 80 + 4) == gpu_rgb5551(0, 15, 31));
    assert(sim_target_pixel(700 + 4, 160 + 4) == gpu_rgb5551(3, 8, 1));

    /* Force evictions, overwrite page 4 with 0x0904, re-sample all three depths */
    churn_atlas(4, 300);
    vram[258 * 1024 + 320 + 4] = ps1_rgb555(15, 31, 0);
    vram[259 * 1024 + 320 + 4] = ps1_rgb555(15, 0, 31);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            vram[y * 1024 + 256 + x] = 0x0904; /* r=4, g=8, b=2 */
    renderer_update_caches(320, 258, 256, 2, 0);
    renderer_update_caches(256, 0, 64, 64, 0);

    set_texpage(0, 4, 0); draw_sprite64(700, 0, 20, 258);
    set_texpage(1, 4, 0); draw_sprite64(700, 80, 20, 259);
    set_texpage(2, 4, 0); draw_sprite64(700, 160, 0, 0);
    renderer_flush_queues();
    assert(sim_target_pixel(700 + 4, 4) == gpu_rgb5551(15, 31, 0));
    assert(sim_target_pixel(700 + 4, 80 + 4) == gpu_rgb5551(15, 0, 31));
    assert(sim_target_pixel(700 + 4, 160 + 4) == gpu_rgb5551(4, 8, 2));

    assert(atlas_searches > searches_before);
    finish_frame();
}

// Forced mask writes may share an additive batch. Compare both the
// overlap and its edges with a draw-by-draw flush, including alpha.
static void additive_mask_overlap(void)
{
    pica_frame_started();
    area(0, 0, 1024, 512, 0, 0);
    clear();
    u32 state[] = {0xe1000020, 0xe6000001};
    commands(state, 2);
    for (int i = 0; i < 2; i++) {
        int x = 100 + i * 80;
        u32 a[] = {0x62000060, xy(x, 80), xy(32, 24)};
        u32 b[] = {0x62006000, xy(x + 16, 80), xy(32, 24)};
        triangle(8, 8, 24, 8, 8, 24); // distinct opaque state before deferring
        commands(a, 3);
        if (!i) renderer_flush_queues();
        commands(b, 3);
        renderer_flush_queues();
    }
    for (int x = 100; x < 148; x++) {
        unsigned value = sim_target_pixel(x, 90);
        assert(value && value == sim_target_pixel(x + 80, 90));
    }
    u32 reset[] = {0xe6000000, 0xe1000000};
    commands(reset, 2);
    finish_frame();
}

// A Home page or the previous game can occupy the next render target.
// A title that only paints a logo must start with black everywhere else.
static void begin_with_reused_vram(void)
{
    extern C3D_Tex pica_vram_target;
    uint16_t *pixels = pica_vram_target.data;
    memset(pixels, 0xa5, sizeof(vram));
    assert(pica_game_begin(true));
    for (size_t i = 0; i < sizeof(vram) / sizeof(*pixels); ++i)
        assert(pixels[i] == 0);
}

// GP0(E6h) bit 0 (PSX-SPX "Mask Bit Setting"): every pixel a primitive writes
// gets mask bit 1, whatever its blending or texel STP; transparent texels
// (0000) write nothing. A following E6 bit 1 draw must leave all of them.
static int forced_mask_case(const char *name, u32 *prim, int n, int x0, int y0)
{
    clear();
    area(0, 0, 1024, 512, 0, 0);
    // 15-bit texture at (640,0): opaque, STP and transparent texels in columns
    pica_settle_rect(640, 0, 16, 16);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            vram[y * 1024 + 640 + x] = x % 3 == 0 ? 0x001f : x % 3 == 1 ? 0xfc00 : 0;
    renderer_update_caches(640, 0, 16, 16, 0);
    u32 force = 0xe6000001, check = 0xe6000002, none = 0xe6000000;
    commands(&force, 1);
    commands(prim, n);
    renderer_flush_queues();
    if (getenv("MASK_DEBUG")) fprintf(stderr, "  %s before check: %04x %04x %04x\n", name, sim_target_pixel(x0, y0), sim_target_pixel(x0 + 1, y0), sim_target_pixel(x0 + 2, y0));
    commands(&check, 1);
    u32 green[] = {0x6000ff00, xy(0, 0), xy(200, 60)};
    commands(green, 3);
    commands(&none, 1);
    renderer_flush_queues();
    int fail = 0;
    for (int y = 0; y < 16 && !fail; y++)
        for (int x = 0; x < 16; x++) {
            u16 texel = vram[y * 1024 + 640 + x];
            int transparent = n == 3 ? 0 : texel == 0;   // untextured: none
            u16 p = sim_target_pixel(x0 + x, y0 + y);
            int is_green = (p >> 11) == 0 && ((p >> 6) & 31) == 31 && ((p >> 1) & 31) == 0;
            if (is_green != transparent) {
                fprintf(stderr, "FAIL forced mask, %s: pixel (%d,%d) texel %04x -> %04x\n", name, x, y, texel, p);
                fail = 1;
                break;
            }
        }
    if (!fail)
        fprintf(stderr, "PASS forced mask, %s\n", name);
    return fail;
}

// A fill (GP0(02h)) past x 1023 continues at x 0: the CPU must find it
// there before it reads or writes that VRAM (gpulib splits wrapped transfers).
static int wrapped_fill_settle(void)
{
    int fail = 0;
    area(0, 0, 1024, 512, 0, 0);
    u32 wrapping[] = {0x020000ff, xy(1008, 40), xy(32, 4)};   // red at x 1008..1023 and 0..15
    commands(wrapping, 3);
    pica_settle_rect(0, 40, 4, 1);
    if (vram[40 * 1024] != 0x001f) { fprintf(stderr, "FAIL wrapping fill: x 0 not written before the CPU uses it (%04x)\n", vram[40 * 1024]); fail = 1; }
    // and the GPU picture gets it on both sides of the edge (and below y 511)
    renderer_flush_queues();
    if ((sim_target_pixel(1010, 41) >> 11) != 31 || (sim_target_pixel(2, 41) >> 11) != 31) {
        fprintf(stderr, "FAIL wrapping fill on the GPU: x 1010 %04x, x 2 %04x\n", sim_target_pixel(1010, 41), sim_target_pixel(2, 41));
        fail = 1;
    }
    u32 low[] = {0x020000ff, xy(64, 510), xy(16, 4)};   // rows 510, 511, 0, 1
    commands(low, 3);
    renderer_flush_queues();
    if ((sim_target_pixel(70, 511) >> 11) != 31 || (sim_target_pixel(70, 1) >> 11) != 31) {
        fprintf(stderr, "FAIL fill past y 511 on the GPU: y 511 %04x, y 1 %04x\n", sim_target_pixel(70, 511), sim_target_pixel(70, 1));
        fail = 1;
    }
    if (!fail) fprintf(stderr, "PASS a wrapping fill reaches x 0 and y 0, in software VRAM and on the GPU\n");
    return fail;
}

static int forced_mask_draws(void)
{
    set_texpage(2, 10, 0);
    int fail = 0;
    u32 half_mono[] = {0x620000ff, xy(10, 10), xy(16, 16)};
    fail |= forced_mask_case("half-blended untextured", half_mono, 3, 10, 10);
    u32 semi_sprite[] = {0x67000000, xy(40, 10), 0, xy(16, 16)};
    fail |= forced_mask_case("semi-transparent sprite", semi_sprite, 4, 40, 10);
    u32 opaque_sprite[] = {0x65000000, xy(70, 10), 0, xy(16, 16)};
    fail |= forced_mask_case("opaque sprite", opaque_sprite, 4, 70, 10);
    u32 add_page = 0xe1000000u | 10 | (2 << 7) | (1 << 5);   // B+F
    commands(&add_page, 1);
    u32 add_sprite[] = {0x67000000, xy(100, 10), 0, xy(16, 16)};
    fail |= forced_mask_case("additive sprite", add_sprite, 4, 100, 10);
    for (unsigned mode = 2; mode <= 3; mode++) {   // B-F, B+F/4
        u32 page = 0xe1000000u | 10 | (2 << 7) | (mode << 5);
        commands(&page, 1);
        u32 sprite[] = {0x67000000, xy(130, 10), 0, xy(16, 16)};
        fail |= forced_mask_case(mode == 2 ? "subtractive sprite" : "quarter sprite", sprite, 4, 130, 10);
        u32 mono[] = {0x620000ff, xy(160, 10), xy(16, 16)};
        fail |= forced_mask_case(mode == 2 ? "subtractive untextured" : "quarter untextured", mono, 3, 160, 10);
    }
    set_texpage(2, 10, 0);
    u32 mixed[] = {0x620000ff, xy(10, 40), xy(8, 8), 0x67000000, xy(40, 10), 0, xy(16, 16)};
    fail |= forced_mask_case("untextured and sprite in one half batch", mixed, 7, 40, 10);
    return fail;
}

int main(void)
{
    extern int pica_debug;
    const char *debug = getenv("GPU_DEBUG");
    if (debug) pica_debug = strtol(debug, NULL, 0);
    const char *submit = getenv("PICA_SUBMIT");
    if (submit) pica_submit = strtoul(submit, NULL, 0);
    const char *prims = getenv("PICA_PRIMS");
    if (prims) pica_prims = strtoul(prims, NULL, 0);
    gpu.vram=vram;
    renderer_init();
    unsigned shader=0;
    assert(pica_init(&shader,4));
    begin_with_reused_vram();
    pica_frame_started();

    // CPU movie scanout must see deferred fills AND newer GPU primitives.
    void vout_set_config(const struct rearmed_cbs *);
    int vout_update(struct psx_gpu *,int,int);
    struct rearmed_cbs movie_cbs={0};
    movie_cbs.pl_vout_set_mode=movie_mode; movie_cbs.pl_vout_flip=movie_flip;
    vout_set_config(&movie_cbs);
    gpu.status=PSX_GPU_STATUS_RGB24;
    gpu.screen.w=gpu.screen.hres=320; gpu.screen.h=gpu.screen.vres=240;
    memset(vram, 0x55, sizeof(vram));
    renderer_update_caches(0,0,1024,512,1);
    area(0,0,1024,512,0,0);
    u32 movie[]={0x02000000,xy(0,0),xy(480,240),
        0x600000ff,xy(32,32),xy(16,16)};
    commands(movie,6);
    assert(vout_update(&gpu,0,0)==1);
    assert(vram[10*1024+10]==0);
    assert(vram[36*1024+36]==31);
    assert(vout_update(&gpu,0,0)==1);
    assert(vram[36*1024+36]==31); // no old fill may overwrite newer RGB

    // Left-clipping one RGB pixel advances three bytes: the CPU scanout
    // begins on the high byte of word 32 and must also settle word 33.
    u32 clipped_movie[]={0x600000ff,xy(32,6),xy(2,1)};
    commands(clipped_movie,3);
    vram[6*1024+32]=vram[6*1024+33]=0x5555;
    gpu.screen.x=-1; gpu.screen.w=2; gpu.screen.h=1;
    assert(vout_update(&gpu,31,6)==1);
    assert(vram[6*1024+32]==31 && vram[6*1024+33]==31);
    gpu.screen.x=0; gpu.screen.w=320; gpu.screen.h=240;
    gpu.status=0; pica_drop_fills();

    // A blocked skip must return at E3 so gpulib can reconsider the area.
    // Preserve the entire batch when its presentation is still pending.
    u32 boundary[]={0xe3000000,0xe4000000|319|(239<<10)};
    for(int pending=0;pending<2;pending++) {
        u32 ex[8]={0}; int sum=0,last=0,cmd=0;
        gpu.frameskip.active=1; gpu.frameskip.allow=0;
        gpu.frameskip.frame_ready=pending;
        assert(renderer_do_cmd_list(boundary,2,ex,&sum,&last,&cmd)==(pending?2:1));
        assert(sum==0 && last==0);
    }
    psx3d_skipgate=0;
    u32 ex[8]={0}; int sum=0,last=0,cmd=0;
    gpu.frameskip.frame_ready=0;
    assert(renderer_do_cmd_list(boundary,2,ex,&sum,&last,&cmd)==2);
    psx3d_skipgate=1; gpu.frameskip.active=0;

    // Equivalent polygons cross both edges of both Crash framebuffers.
    // The right-buffer right edge used to wrap vertices separately and
    // then reject a legitimate 40px-wide triangle as >1023px wide.
    u16 edge[2][2][32*32];
    for(int bank=0;bank<2;bank++)for(int side=0;side<2;side++) {
        clear();
        area(bank*512,0,bank*512+512,240,bank*512+256,120);
        int x=side?236:-276;
        triangle(x,-20,x+40,-20,x,20);
        renderer_flush_queues();
        for(int y=0;y<32;y++)for(int k=0;k<32;k++)
            edge[bank][side][y*32+k]=sim_target_pixel(bank*512+(side?480:0)+k,96+y);
        pixel(bank*512+(side?495:2),105,true);
    }
    assert(!memcmp(edge[0],edge[1],sizeof(edge[0])));

    // An inside-area primitive ending exactly at the target edge uses
    // the fast path. It must use the same PICA boundary clamp as clipping.
    clear(); area(512,0,1024,240,768,120);
    triangle(236,-20,256,-20,236,20);
    pixel(1008,105,true);

    clear(); area(0,0,1024,512,-1024,0);
    triangle(-16,100,24,100,-16,140); // common wrap: -1040 -> 1008
    pixel(1010,105,true);
    clear(); area(0,0,1024,512,0,-1024);
    triangle(100,-524,140,-524,100,-484); // common Y wrap: -1548 -> 500
    pixel(105,505,true);

    clear(); area(0,0,1024,512,0,0);
    triangle(0,100,1023,100,0,140); // exactly 1023 wide is legal
    pixel(5,105,true);
    clear(); triangle(-1,100,1023,100,-1,140); // 1024 wide is illegal
    pixel(5,105,false);
    triangle(10,0,50,0,10,511); // exactly 511 tall is legal
    pixel(15,5,true);
    clear(); triangle(10,-1,50,-1,10,511); // 512 tall is illegal
    pixel(15,5,false);

    // Inverted and empty drawing areas (E4 x2 < E3 x1 or y2 < y1) must draw nothing.
    {
        static const int inv[4][4] = {
            { 320, 0, 256, 240 },   // dx2 < dx1 (inverted X)
            { 100, 0, 100, 240 },   // dx2 == dx1 (empty X)
            { 0, 200, 320, 100 },   // dy2 < dy1 (inverted Y)
            { 0, 100, 320, 100 },   // dy2 == dy1 (empty Y)
        };
        for (int i = 0; i < 4; i++) {
            clear();
            area(inv[i][0], inv[i][1], inv[i][2], inv[i][3], 0, 0);
            renderer_flush_queues();
            unsigned draws_before = sim_c3d_draws;
            triangle(0, 0, 639, 0, 0, 239);
            u32 q[] = { 0x280000ff, xy(0, 0), xy(639, 0), xy(0, 239), xy(639, 239) };
            commands(q, 5);
            renderer_flush_queues();
            if (inv[i][2] < inv[i][0] || inv[i][3] < inv[i][1])
                assert(sim_c3d_draws == draws_before);
            pixel(10, 10, false);
            pixel(280, 120, false);
        }
    }
    area(0,0,1024,512,0,0);

    // A quad's size limit is per triangle: retain its legal second half.
    u32 quad[]={0x280000ff,xy(-1000,10),xy(10,10),xy(30,30),xy(50,10)};
    commands(quad,5); pixel(30,15,true);
    // The two halves must also get their own wrapped minimum.
    clear(); area(0,0,1024,512,-1024,0);
    u32 wrapped_quad[]={0x280000ff,xy(-16,100),xy(24,100),xy(-16,140),xy(24,140)};
    commands(wrapped_quad,5); pixel(1010,105,true);

    clear(); area(0,0,1024,512,0,0);
    triangle(100,100,140,100,100,140);
    // No texture feedback: fine bookkeeping stays disabled. An explicit
    // read of GPU drawing enables it safely, and a state reset drops it.
    char stats[2048];
    pica_stats(stats,sizeof(stats)); assert(strstr(stats,"rtt old"));
    pica_readback_rect(100,100,8,8);
    pica_stats(stats,sizeof(stats)); assert(strstr(stats,"rtt new"));
    pica_drop_fills();
    pica_stats(stats,sizeof(stats)); assert(strstr(stats,"rtt old"));
    triangle(100,100,140,100,100,140);
    unsigned draws=sim_c3d_draws;
    pica_prepare_present();
    assert(sim_c3d_draws>draws); // flush the final pending batch here
    C3D_Tex *tex; float l,t,r,b,w,h;
    gpu.screen.w=512; gpu.screen.h=240;
    draws=sim_c3d_draws;
    assert(pica_picture(&tex,&l,&t,&r,&b,&w,&h)==PICA_PIC_GPU);
    assert(pica_picture(&tex,&l,&t,&r,&b,&w,&h)==PICA_PIC_GPU);
    assert(sim_c3d_draws==draws); // stereo queries cannot rebind/draw

    // A real flip followed by a large skipped-frame fill must retain red
    // in the presented texture even though PS1 VRAM itself is now black.
    for(int y=0;y<=256;y+=256) {
        gpu.frameskip.set=1; gpu.screen.src_y=y;
        u32 fill[]={0x020000ff,xy(0,y),xy(1023,240)};
        commands(fill,3); renderer_flush_queues(); pica_flip();
        clear(); pica_prepare_present();
        assert(pica_picture(&tex,&l,&t,&r,&b,&w,&h)==PICA_PIC_GPU);
        assert((((u16*)tex->data)[sim_tiled(20,y+20,1024)]>>11)==31);
        pixel(20,y+20,false);
    }
    renderer_update_caches(0,0,1024,512,1); // loading a state invalidates hold
    pica_prepare_present();
    assert(pica_picture(&tex,&l,&t,&r,&b,&w,&h)==PICA_PIC_GPU);
    assert(((u16*)tex->data)[sim_tiled(20,276,1024)]==0);
    gpu.status=PSX_GPU_STATUS_BLANKING;
    assert(pica_picture(&tex,&l,&t,&r,&b,&w,&h)==PICA_PIC_NONE);
    gpu.status=PSX_GPU_STATUS_RGB24;
    assert(pica_picture(&tex,&l,&t,&r,&b,&w,&h)==PICA_PIC_CPU);

    // Uploads while no GPU frame is open (frame skip, RE2 loading a camera's
    // background in 20 strips) must not push stale CPU VRAM over GPU drawing.
    gpu.status=0; gpu.frameskip.set=0;
    area(0,0,1024,512,0,0);
    clear(); triangle(100,100,160,100,100,160); pixel(110,110,true);
    finish_frame();
    for(int i=0;i<20;i++) {
        int x=600+(i%10)*16, y=300+(i/10)*100;
        pica_settle_rect(x,y,16,100);
        for(int r=0;r<100;r++)for(int c=0;c<16;c++) vram[(y+r)*1024+x+c]=0x001f; // PS1 red
        renderer_update_caches(x,y,16,100,0);
    }
    pica_frame_started();   // the next GPU frame pushes them
    pixel(110,110,true);   // the GPU drawing survives
    pixel(605,305,true);   // the uploads arrived
    pixel(300,300,false);

    // A CPU read right after an upload made while no GPU frame is open must
    // return the upload, not the older GPU drawing under it (RE2 read its
    // screen back and kept the previous camera's characters).
    pica_open_frame=open_frame;
    clear(); triangle(300,300,360,300,300,360); pixel(310,310,true);
    finish_frame();
    pica_settle_rect(296,296,64,64);
    for(int r=0;r<64;r++)for(int c=0;c<64;c++) vram[(296+r)*1024+296+c]=0x03e0; // PS1 green
    renderer_update_caches(296,296,64,64,0);
    pica_readback_rect(296,296,64,64);
    assert(vram[310*1024+310]==0x03e0);
    pixel(310,310,false);
    pica_open_frame=NULL;
    finish_frame();
    pica_game_end();
    begin_with_reused_vram();
    atlas_refill();
    for (int mode = 0; mode < 2; ++mode) {
        pica_game_end();
        assert(pica_game_begin(true));
        atlas_texture_changes(mode != 0);
    }
    puts("PICA texture changes under 2x2 eviction, both RTT modes: PASS");
    pica_game_end();
    assert(pica_game_begin(true));
    additive_mask_overlap();
    pica_game_end();
    assert(pica_game_begin(true));
    pica_frame_started();
    int mask_fail = forced_mask_draws() | wrapped_fill_settle();
    pica_frame_ended();
    assert(!mask_fail);
    pica_exit();
    puts("polygon edges, size limits, presentation handoff and held frames: PASS");
    return 0;
}
