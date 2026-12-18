/* Exercise the production hunk readers, ISO adapters and sector cache. */
#include <stdarg.h>
#include <stdio.h>
#ifndef CHD_READER_SOURCE
#define CHD_READER_SOURCE "../../core/libpcsxcore/cdriso.c"
#endif
#include CHD_READER_SOURCE
#include "../../core/libpcsxcore/cdrom-async.c"
#undef fprintf

PcsxConfig Config;
void SysPrintf(const char *fmt, ...) { (void)fmt; }
void slock_lock(slock_t *lock) { (void)lock; }
void slock_unlock(slock_t *lock) { (void)lock; }

#define REQUIRE(x) do { if (!(x)) { \
 fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define HUNK (2448 * 2)
static unsigned char storage[HUNK * 2];
static struct cached_buf sectors[4];
static chd_header header;
static chd_error wanted_error;
static unsigned attempts;

#ifdef CHD_TEST_STUB
chd_error chd_read(chd_file *chd, uint32_t hunk, void *out)
{
 (void)chd;
 attempts++;
 if (wanted_error && hunk == 1) {
  /* A decoder can overwrite some of the old hunk before it fails. */
  if (wanted_error == CHDERR_DECOMPRESSION_ERROR) memset(out, 0xee, 100);
  return wanted_error;
 }
 memset(out, 0x31 + hunk, HUNK);
 return CHDERR_NONE;
}
#endif

static void reset(chd_file *chd, const chd_header *h)
{
 static __typeof__(*chd_img) image;
 memset(&image, 0, sizeof(image));
 chd_img = &image;
 chd_img->chd = chd;
 chd_img->header = h;
 chd_img->buffer = storage;
 chd_img->sectors_per_hunk = h->hunkbytes / 2448;
 chd_img->current_hunk[0] = chd_img->current_hunk[1] = ~0u;
 cdimg_read_func = cdread_chd;
 cdimg_read_sub_func = cdread_sub_chd;
 subChanMixed = TRUE;
 subChanRaw = FALSE;
 cddaBigEndian = TRUE;
 multifile = FALSE;
 numtracks = 1;
 ti[1].start = 150;
 ti[1].length = 6;
 ti[1].start_offset = 0;
 ti[1].type = CDRT_DATA;
 memset(&acdrom, 0, sizeof(acdrom));
 acdrom.buf_cache = sectors;
 acdrom.buf_cnt = 4;
 acdrom.have_subchannel = 1;
 acdrom.thread = (sthread_t *)&image;
 acdrom.read_lock = acdrom.buf_lock = (slock_t *)&image;
 for (unsigned i = 0; i < 4; i++) sectors[i].lba_wflag = ~0u;
 attempts = 0;
}

static void filled(const void *buf, unsigned char byte, size_t size)
{
 const unsigned char *p = buf;
 for (size_t i = 0; i < size; i++) REQUIRE(p[i] == byte);
}

enum path { DATA, AUDIO, SUB, ASYNC_DATA, ASYNC_AUDIO, ASYNC_SUB };
static int read_sector(enum path path, unsigned sector, void *out)
{
 unsigned char msf[3] = {0, 2, sector};
 ti[1].type = (path == AUDIO || path == ASYNC_AUDIO) ? CDRT_CDDA : CDRT_DATA;
 switch (path) {
 case DATA: return ISOreadTrack(msf, out);
 case AUDIO: return ISOreadCDDA(msf, out);
 case SUB: return ISOreadSub(msf, out);
 case ASYNC_DATA: return cdra_do_read(msf, 0, out, NULL);
 case ASYNC_AUDIO: return cdra_readCDDA(msf, out);
 case ASYNC_SUB: return cdra_readSub(msf, out);
 }
 return 99;
}

static void failures(chd_file *chd, const chd_header *h)
{
 unsigned char out[2352];
#ifdef CHD_TEST_STUB
 chd_error failure = wanted_error;
#endif
 for (enum path path = DATA; path <= ASYNC_SUB; path++) {
  reset(chd, h);
  size_t size = (path == SUB || path == ASYNC_SUB) ? 96 : sizeof(out);
  unsigned slot = size == 96 ? 1 : 0;
  REQUIRE(read_sector(path, 0, out) == 0);
  filled(out, 0x31, size);
  REQUIRE(chd_img->current_hunk[slot] == 0);
  for (unsigned repeat = 0; repeat < 3; repeat++) {
   memset(out, 0x99, sizeof(out));
   REQUIRE(read_sector(path, 2, out) == -1);
   REQUIRE(chd_img->current_hunk[slot] == ~0u);
   filled(out, (path == AUDIO || path == ASYNC_AUDIO) ? 0 : 0x99, size);
  }
#ifdef CHD_TEST_STUB
  REQUIRE(attempts == 4); /* Same failed hunk is read again every time. */
#endif
  REQUIRE(read_sector(path, 0, out) == 0); /* Overwritten old slot is invalid too. */
  filled(out, 0x31, size);
  REQUIRE(read_sector(path, 4, out) == 0);
  filled(out, 0x33, size);
#ifdef CHD_TEST_STUB
  wanted_error = CHDERR_NONE;
  REQUIRE(read_sector(path, 2, out) == 0); /* The same hunk recovers without reopening. */
  filled(out, 0x32, size);
  wanted_error = failure;
#endif
 }
}

static void prefetch(chd_file *chd, const chd_header *h)
{
 unsigned char out[2352];
 for (unsigned audio = 0; audio < 2; audio++) {
  reset(chd, h);
  ti[1].type = audio ? CDRT_CDDA : CDRT_DATA;
  u32 flag = audio ? 1u << 31 : 0;
  lbacache_do(0, flag);
  REQUIRE(lbacache_get(0, out, NULL, audio) == 1);
  filled(out, 0x31, sizeof(out));
  for (unsigned repeat = 0; repeat < 3; repeat++) {
   lbacache_do(2, flag);
   REQUIRE(acdrom.prefetch_failed == 1);
   REQUIRE(lbacache_get(2, out, NULL, audio) == 0);
   REQUIRE(chd_img->current_hunk[0] == ~0u);
  }
  lbacache_do(4, flag);
  REQUIRE(acdrom.prefetch_failed == 0);
  REQUIRE(lbacache_get(4, out, NULL, audio) == 1);
  filled(out, 0x33, sizeof(out));
 }
}

static void cache_slots(chd_file *chd, const chd_header *h)
{
 unsigned char out[2352];
 reset(chd, h);
 REQUIRE(read_sector(DATA, 0, out) == 0);
 REQUIRE(read_sector(SUB, 4, out) == 0);
 REQUIRE(read_sector(DATA, 2, NULL) == -1);
 REQUIRE(chd_img->current_hunk[0] == ~0u);
 REQUIRE(chd_img->current_hunk[1] == 2);
 REQUIRE(read_sector(SUB, 4, out) == 0);
 filled(out, 0x33, 96);
 REQUIRE(read_sector(DATA, 0, out) == 0);
 REQUIRE(read_sector(SUB, 2, out) == -1);
 REQUIRE(chd_img->current_hunk[0] == 0);
 REQUIRE(chd_img->current_hunk[1] == ~0u);
 REQUIRE(read_sector(DATA, 0, out) == 0);
 filled(out, 0x31, sizeof(out));
#ifdef CHD_TEST_STUB
 REQUIRE(attempts == 5); /* The unaffected slot stays a hit. */
#endif
}

#ifndef CHD_TEST_STUB
#include "psxcounters.h"
#include "psxevents.h"
#include "cdrom_bits.h"

psxRegisters psxRegs;
Rcnt rcnts[4];
char CdromId[10];
unsigned char *sbi_sectors;
int sbi_len;
static u32 guest_hw[0x10000 / sizeof(u32)];

static void volume(unsigned char ll, unsigned char lr, unsigned char rl, unsigned char rr, unsigned cycle) {}
static void xa(xa_decode_t *pcm, unsigned cycle, int start) {}
static int cdda(short *pcm, int bytes, unsigned cycle, int start) { return 0; }
SPUsetCDvol SPU_setCDvol = volume;
SPUplayADPCMchannel SPU_playADPCMchannel = xa;
SPUplayCDDAchannel SPU_playCDDAchannel = cdda;

void scond_signal(scond_t *cond) { (void)cond; }
int CDR__getStatus(struct CdrStat *stat) { memset(stat, 0, sizeof(*stat)); return 0; }
int CheckCdrom(void) { return 0; }
u16 calcCrc(const u8 *data, int len) { return 0; }
void CheckPPFCache(u8 *buf, u8 m, u8 s, u8 f) {}
int xa_decode_sector(xa_decode_t *state, const u8 *data, int first) { return 0; }

static void event(unsigned event, void (*handle)(void))
{
 REQUIRE(psxRegs.interrupt & (1u << event));
 psxRegs.cycle = psxRegs.event_cycles[event];
 psxRegs.interrupt &= ~(1u << event);
 handle();
}

static void guest_response(unsigned irq, unsigned status)
{
 cdrWrite0(1);
 REQUIRE((cdrRead3() & 31) == irq);
 REQUIRE(cdrRead1() == status);
 cdrWrite3(31);
 cdrWrite0(0);
}

static void guest_command(unsigned cmd)
{
 cdrWrite1(cmd);
 event(PSXINT_CDR, cdrInterrupt);
}

static void guest_read_error(FILE *f, chd_file *chd, const chd_header *h)
{
 reset(chd, h);
 cdHandle = f;
 memset(&psxRegs, 0, sizeof(psxRegs));
 psxRegs.ptrs.psxH = (u8 *)guest_hw;
 cdrReset();
 guest_command(CdlNop);
 guest_response(Acknowledge, STATUS_ROTATING | STATUS_SHELLOPEN);
 cdrWrite2(0);
 cdrWrite2(2);
 cdrWrite2(1);  /* Last readable sector before the damaged hunk. */
 guest_command(CdlSetloc);
 guest_response(Acknowledge, STATUS_ROTATING);
 guest_command(CdlReadN);
 guest_response(Acknowledge, STATUS_ROTATING);
 event(PSXINT_CDREAD, cdrPlayReadInterrupt);
 event(PSXINT_CDREAD, cdrPlayReadInterrupt);
 guest_response(DataReady, STATUS_READ | STATUS_ROTATING);
 guest_command(CdlNop);  /* Hold INT3 while the next scheduled read fails. */
 event(PSXINT_CDREAD, cdrPlayReadInterrupt);
 guest_response(Acknowledge, STATUS_READ | STATUS_ROTATING);
 event(PSXINT_CDR, cdrInterrupt);
 guest_response(DiskError, STATUS_READ | STATUS_ROTATING | STATUS_ERROR);
 REQUIRE(!(cdrRead0() & 0x40));
 cdrWrite3(0x80);
 REQUIRE(cdrRead2() == 0x31);
 cdHandle = NULL;
}
#endif

int main(int argc, char **argv)
{
#ifdef CHD_TEST_STUB
 (void)argc; (void)argv;
 header.hunkbytes = HUNK;
 wanted_error = CHDERR_READ_ERROR;
 failures(NULL, &header);
 wanted_error = CHDERR_DECOMPRESSION_ERROR;
 failures(NULL, &header);
 wanted_error = CHDERR_READ_ERROR;
 prefetch(NULL, &header);
 cache_slots(NULL, &header);
 puts("CHD injected read/decode failures: PASS");
#else
 REQUIRE(argc == 3);
 for (int i = 1; i < argc; i++) {
  chd_file *chd = NULL;
  FILE *f = fopen(argv[i], "rb");
  REQUIRE(f != NULL);
  REQUIRE(chd_open_file(f, CHD_OPEN_READ, NULL, &chd) == CHDERR_NONE);
  const chd_header *h = chd_get_header(chd);
  REQUIRE(h->hunkbytes == HUNK);
  chd_error err = chd_read(chd, 1, storage);
  REQUIRE(err == (i == 1 ? CHDERR_READ_ERROR : CHDERR_DECOMPRESSION_ERROR));
  failures(chd, h);
  prefetch(chd, h);
  cache_slots(chd, h);
  guest_read_error(f, chd, h);
  chd_close(chd);
  fclose(f);
 }
 puts("CHD truncated/corrupt compressed fixtures through the guest interrupt registers: PASS");
#endif
 return 0;
}
