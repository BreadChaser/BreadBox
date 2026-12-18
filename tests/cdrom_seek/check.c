#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "cdrom.h"
#include "cdrom-async.h"
#include "cdrom_bits.h"
#include "psxevents.h"
#include "psxcounters.h"
#include "ppf.h"

psxRegisters psxRegs;
PcsxConfig Config;
char CdromId[10];
static u32 hw[0x10000 / sizeof(u32)];
static u8 sector[CD_FRAMESIZE_RAW];
static unsigned sector_reads;
static unsigned fail_read;

static void volume(unsigned char ll, unsigned char lr, unsigned char rl, unsigned char rr, unsigned int cycle) {}
static void xa(xa_decode_t *pcm, unsigned int cycle, int is_start) {}
static int cdda(short *pcm, int bytes, unsigned int cycle, int is_start) { return 0; }
SPUsetCDvol SPU_setCDvol = volume;
SPUplayADPCMchannel SPU_playADPCMchannel = xa;
SPUplayCDDAchannel SPU_playCDDAchannel = cdda;

void SysPrintf(const char *format, ...) {}
unsigned char *sbi_sectors;
int sbi_len;
Rcnt rcnts[4];
void CheckPPFCache(unsigned char *data, unsigned char m, unsigned char s, unsigned char f) {}
u16 calcCrc(u8 *data, int len) { return 0; }
int CheckCdrom(void) { return 0; }
int xa_decode_sector(xa_decode_t *state, const unsigned char *data, int first_sector) { return 0; }

int cdra_getStatus(struct CdrStat *status)
{
    *status = (struct CdrStat){ .Type = CDRT_DATA };
    return 0;
}

int cdra_getTN(unsigned char *tracks)
{
    tracks[0] = tracks[1] = 1;
    return 0;
}

int cdra_getTD(int track, unsigned char *msf)
{
    msf[0] = msf[1] = 0;
    msf[2] = track ? 2 : 30;
    return 0;
}

int cdra_prefetch(unsigned char m, unsigned char s, unsigned char f, int is_cdda)
{
    return 1;
}

int cdra_readTrack(const unsigned char *msf)
{
    sector_reads++;
    if (sector_reads == fail_read) {
        memset(sector, 0xee, sizeof(sector));
        return -1;
    }
    memcpy(sector, msf, 3);
    return 0;
}

int cdra_readSub(const unsigned char *msf, void *data) { return -1; }
int cdra_readCDDA(const unsigned char *msf, void *data) { return -1; }
void *cdra_getBuffer(void) { return sector; }

static void run_event(unsigned event, void (*handle)(void))
{
    assert(psxRegs.interrupt & (1u << event));
    psxRegs.cycle = psxRegs.event_cycles[event];
    psxRegs.interrupt &= ~(1u << event);
    handle();
}

static void response(unsigned irq, unsigned status, int error)
{
    cdrWrite0(1);
    unsigned actual_irq = cdrRead3() & 0x1f;
    if (actual_irq != irq)
        fprintf(stderr, "expected CD interrupt %u, got %u\n", irq, actual_irq);
    assert(actual_irq == irq);
    assert(cdrRead1() == status);
    if (error >= 0)
        assert(cdrRead1() == error);
    cdrWrite3(0x1f);
    cdrWrite0(0);
}

static void command(unsigned cmd)
{
    cdrWrite1(cmd);
    run_event(PSXINT_CDR, cdrInterrupt);
}

static void setloc(unsigned minutes, unsigned seconds, unsigned frames, unsigned status)
{
    cdrWrite2(minutes);
    cdrWrite2(seconds);
    cdrWrite2(frames);
    command(CdlSetloc);
    response(Acknowledge, status, -1);
}

static void no_response(void)
{
    cdrWrite0(1);
    assert((cdrRead3() & 0x1f) == NoIntr);
    assert(!(cdrRead0() & 0x20));
    cdrWrite0(0);
}

static void reset_controller(u32 cycle)
{
    memset(&psxRegs, 0, sizeof(psxRegs));
    psxRegs.ptrs.psxH = (u8 *)hw;
    psxRegs.cycle = cycle;
    cdrReset();
    sector_reads = fail_read = 0;
    command(CdlNop);  // clear the drive's sticky shell-open flag
    response(Acknowledge, STATUS_ROTATING | STATUS_SHELLOPEN, -1);
}

static u32 start_seek(unsigned seek, u32 cycle)
{
    reset_controller(cycle);
    setloc(0x01, 0x23, 0x70, STATUS_ROTATING);
    command(seek);
    response(Acknowledge, STATUS_ROTATING, -1);
    return psxRegs.event_cycles[PSXINT_CDR];
}

static void pause_during_seek(unsigned seek, u32 cycle)
{
    u32 deadline = start_seek(seek, cycle);
    command(CdlPause);
    response(DiskError, STATUS_SEEK | STATUS_ROTATING | STATUS_ERROR, ERROR_NOTREADY);
    command(CdlPause);
    response(DiskError, STATUS_SEEK | STATUS_ROTATING | STATUS_ERROR, ERROR_NOTREADY);
    assert(sector_reads == 0);
    assert(psxRegs.event_cycles[PSXINT_CDREAD] == deadline);
    assert(psxRegs.intCycle[PSXINT_CDREAD].sCycle + psxRegs.intCycle[PSXINT_CDREAD].cycle == deadline);
    run_event(PSXINT_CDREAD, cdrPlayReadInterrupt);
    assert(sector_reads == 1);
    assert(sector[0] == 1 && sector[1] == 23 && sector[2] == 70);
    no_response();
    command(CdlPause);
    response(Acknowledge, STATUS_ROTATING, -1);
    run_event(PSXINT_CDR, cdrInterrupt);
    response(Complete, STATUS_ROTATING, -1);
}

static void stop_replaces_seek(void)
{
    start_seek(CdlSeekL, 10000000);
    command(CdlStop);
    response(Acknowledge, STATUS_SEEK | STATUS_ROTATING, -1);
    assert(!(psxRegs.interrupt & (1u << PSXINT_CDREAD)));
    run_event(PSXINT_CDR, cdrInterrupt);
    response(Complete, 0, -1);
    assert(sector_reads == 0);
}

static void setloc_during_seek(void)
{
    start_seek(CdlSeekL, 10000000);
    setloc(0x02, 0x40, 0x15, STATUS_SEEK | STATUS_ROTATING);
    assert(!(psxRegs.interrupt & (1u << PSXINT_CDR)));
    run_event(PSXINT_CDREAD, cdrPlayReadInterrupt);
    no_response();
    assert(sector_reads == 1);
    assert(sector[0] == 1 && sector[1] == 23 && sector[2] == 70);
    command(CdlNop);
    response(Acknowledge, STATUS_ROTATING, -1);
    command(CdlSeekL);
    response(Acknowledge, STATUS_ROTATING, -1);
    run_event(PSXINT_CDR, cdrInterrupt);
    response(Complete, STATUS_ROTATING, -1);
    assert(sector_reads == 2);
    assert(sector[0] == 2 && sector[1] == 40 && sector[2] == 15);
}

static void read_replaces_seek(void)
{
    start_seek(CdlSeekL, 10000000);
    command(CdlReadN);
    response(Acknowledge, STATUS_SEEK | STATUS_ROTATING, -1);
    assert(!(psxRegs.interrupt & (1u << PSXINT_CDR)));
    for (unsigned i = 0; i < 3 && sector_reads == 0; i++) {
        no_response();
        run_event(PSXINT_CDREAD, cdrPlayReadInterrupt);
    }
    response(DataReady, STATUS_READ | STATUS_ROTATING, -1);
    assert(sector_reads == 1);
    assert(sector[0] == 1 && sector[1] == 23 && sector[2] == 70);
}

static void seek_replaces_seek(void)
{
    start_seek(CdlSeekL, 10000000);
    command(CdlSeekP);
    response(Acknowledge, STATUS_SEEK | STATUS_ROTATING, -1);
    assert(!(psxRegs.interrupt & (1u << PSXINT_CDREAD)));
    assert(sector_reads == 0);
    run_event(PSXINT_CDR, cdrInterrupt);
    response(Complete, STATUS_ROTATING, -1);
    no_response();
    assert(sector_reads == 1);
    assert(sector[0] == 1 && sector[1] == 23 && sector[2] == 70);
}

static void transfer(unsigned frame)
{
    assert(!(cdrRead0() & 0x40));
    cdrWrite3(0x80);  // expose the current sector buffer to the guest
    assert(cdrRead0() & 0x40);
    assert(cdrRead2() == 1);
    assert(cdrRead2() == 23);
    assert(cdrRead2() == frame);
    cdrWrite3(0);
}

static void read_result(int deferred, int failed)
{
    const unsigned status = STATUS_READ | STATUS_ROTATING;
    reset_controller(10000000);
    setloc(0x01, 0x23, 0x70, STATUS_ROTATING);
    command(CdlReadN);
    response(Acknowledge, STATUS_ROTATING, -1);
    run_event(PSXINT_CDREAD, cdrPlayReadInterrupt);
    no_response();
    run_event(PSXINT_CDREAD, cdrPlayReadInterrupt);
    response(DataReady, status, -1);
    assert(sector_reads == 1);
    transfer(70);

    if (failed)
        fail_read = 2;
    if (deferred)
        command(CdlNop);  // leave INT3 outstanding across the next sector
    run_event(PSXINT_CDREAD, cdrPlayReadInterrupt);
    assert(sector_reads == 2);
    if (deferred) {
        response(Acknowledge, status, -1);
        run_event(PSXINT_CDR, cdrInterrupt);
    }
    response(failed ? DiskError : DataReady, status | (failed ? STATUS_ERROR : 0), -1);
    assert(!!(psxRegs.interrupt & (1u << PSXINT_CDREAD)) == !failed);
    transfer(failed ? 70 : 71);  // a failed sector must not replace the last good sector
    no_response();
}

int main(void)
{
    pause_during_seek(CdlSeekL, 10000000);
    pause_during_seek(CdlSeekP, UINT32_MAX - 100000);
    start_seek(CdlSeekL, 10000000);
    run_event(PSXINT_CDR, cdrInterrupt);
    response(Complete, STATUS_ROTATING, -1);
    assert(sector_reads == 1);
    stop_replaces_seek();
    setloc_during_seek();
    read_replaces_seek();
    seek_replaces_seek();
    read_result(0, 0);
    read_result(0, 1);
    read_result(1, 0);
    read_result(1, 1);
    puts("CD-ROM seek and read interrupt checks passed");
    return 0;
}
