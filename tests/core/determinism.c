/* Synthetic HLE execution + state round trip: no game/BIOS or private fixture. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "libpcsxcore/r3000a.h"
#include "libpcsxcore/database.h"
#include "libpcsxcore/misc.h"
#include "libpcsxcore/psxcounters.h"
#include "libpcsxcore/new_dynarec/new_dynarec.h"
bool pica_init(const void *, unsigned);
bool pica_game_begin(bool);
void pica_frame_started(void);
void pica_frame_ended(void);
void renderer_flush_queues(void);
static uint64_t digest(const void *ptr, size_t n) {
    const unsigned char *p=ptr;
    uint64_t h=1469598103934665603ull;
    while(n--) h=(h^*p++)*1099511628211ull;
    return h;
}
// A state in the tail of the PsyQ wait can preload the entire loop with
// an accelerated countdown. Compare with every instruction executed.
static void test_vwait_preload(void)
{
    const u32 loop = 0x80050000, tail = loop + 19 * 4, stack = 0x801fff00;
    const u32 program[] = {
        0x8fa20010, 0,                  // lw v0,16(sp); nop
        0x2442ffff, 0xafa20010,         // addiu v0,v0,-1; sw v0,16(sp)
        0x8fa20010, 0,                  // lw v0,16(sp); nop
        0x1443000c, 0,                  // bne v0,v1,tail; nop
        0x3c048005, 0x24840100,         // address of the timeout message
        0x0c014060, 0,                  // print the timeout
        0x0c014060, 0x00002021,         // first recovery callback with a0=0
        0x24040003, 0x0c014060, 0x00002821, // second callback with a0=3, a1=0
        0x0801401a, 0,                  // jump to epilogue
        0x3c028005, 0x8c420200, 0,     // lw v0,0x80050200; nop
        0x0044102a, 0x1440ffe8, 0,     // slt v0,v0,a0; bnez v0,loop; nop
        0x8fbf0018, 0x27bd0020,         // lw ra,24(sp); addiu sp,sp,32
        0x03e00008, 0,                  // jr ra; nop
        0x0801401e, 0,                  // idle if the wait unexpectedly exits
    };
    const u32 block[] = {loop, 0};
    u8 *ram = psxRegs.ptrs.psxM;
    u32 *countdown = (void *)(ram + (stack & 0x1fffff) + 16);
    memcpy(ram + (loop & 0x1fffff), program, sizeof(program));
    memcpy(ram + 0x50100, "VSync: timeout", sizeof("VSync: timeout"));
    const u32 callback[] = {0x03e00008, 0}; // jr ra; nop
    memcpy(ram + 0x50180, callback, sizeof(callback));
    *(u32 *)(ram + 0x50200) = 0;
    *countdown = 0x10000;
    countdown[2] = loop + 30 * 4;
    psxRegs.pc = tail;
    psxRegs.GPR.n.sp = stack;
    psxRegs.GPR.n.a0 = 1;
    psxRegs.GPR.n.v1 = (u32)-1;

    const size_t size = retro_serialize_size();
    void *state = malloc(size);
    assert(state && retro_serialize(state, size));
    const int hacks = ndrc_g.hacks;
    u32 count[2];
    for (unsigned accelerated = 0; accelerated < 2; accelerated++) {
        ndrc_g.hacks = accelerated ? hacks : hacks | NDHACK_NO_COMPAT_HACKS;
        new_dynarec_clear_full();
        assert(retro_unserialize(state, size));
        new_dynarec_load_blocks(block, sizeof(block));
        retro_run();
        count[accelerated] = *countdown;
    }
    ndrc_g.hacks = hacks;
    free(state);
    assert(count[0] < 0x10000 && count[0] > 0);
    if (count[0] != count[1]) {
        fprintf(stderr, "VSync timeout countdown at VBlank, full loop %u, accelerated %u\n",
                count[0], count[1]);
        abort();
    }
}


static void assert_frame_cycles(u32 cycles)
{
    psxRcntInit();
    const u32 start = rcnts[3].cycleStart;
    const unsigned first_frame = frame_counter;
    for (unsigned frame = 0; frame < 3; frame++)
        retro_run();
    const u32 elapsed = rcnts[3].cycleStart - start;
    const unsigned frames = frame_counter - first_frame;
    assert(frames && elapsed == cycles * frames);
    printf("CADENCE %.9s %d %u cycles/frame\n", CdromId, Config.FractionalFramerate, elapsed / frames);
}

// Auto mode gives every disc the console frame period; the option still forces 60/50 Hz.
static void test_disc_cadence(void)
{
    static const char serials[][10] = { "SCUS94900", "SCUS94425", "SCUS94901", "SLUS00594", "SLUS00288" };
    Config.PsxType = PSX_TYPE_NTSC;
    for (unsigned i = 0; i < sizeof(serials) / sizeof(serials[0]); i++) {
        memcpy(CdromId, serials[i], sizeof(CdromId));
        Config.FractionalFramerate = -1;
        Config.hacks.fractional_Framerate = 0;
        Apply_Hacks_Cdrom();
        assert(psxGetFps() > 59.81 && psxGetFps() < 59.82);
        assert_frame_cycles(566203);
    }
    Config.FractionalFramerate = 0;
    assert(psxGetFps() == 60.0);
    assert_frame_cycles(564480);
    Config.PsxType = PSX_TYPE_PAL;
    Config.FractionalFramerate = -1;
    assert(psxGetFps() > 49.74 && psxGetFps() < 49.75);
    Config.PsxType = PSX_TYPE_NTSC;
}

void dynarec_microtest(void) {
    static const unsigned shader=0;
    assert(pica_init(&shader,sizeof(shader)));
    assert(pica_game_begin(true));
    size_t size=retro_serialize_size();
    void *saved=malloc(size);
    assert(saved && retro_serialize(saved,size));
    uint64_t hashes[60][3]; unsigned cycles[60];
    for(unsigned pass=0;pass<2;pass++) {
        assert(retro_unserialize(saved,size));
        for(unsigned frame=0;frame<60;frame++) {
            pica_frame_started(); retro_run(); renderer_flush_queues(); pica_frame_ended();
            uint64_t h[]={digest(psxRegs.ptrs.psxM,0x200000),digest(&psxRegs.GPR,sizeof(psxRegs.GPR)),digest(&psxRegs.CP2,sizeof(psxRegs.CP2))};
            if(!pass) {memcpy(hashes[frame],h,sizeof(h)); cycles[frame]=psxRegs.cycle;}
            else {assert(!memcmp(hashes[frame],h,sizeof(h))); assert(cycles[frame]==psxRegs.cycle);}
        }
    }
    assert(*(uint32_t *)(psxRegs.ptrs.psxM+0x100)); // guest actually executed
    free(saved);
    test_vwait_preload();
    test_disc_cadence();
    puts("PASS: synthetic HLE core 60-frame state round trip: every RAM/GPR/CP2 hash and cycle identical");
}
