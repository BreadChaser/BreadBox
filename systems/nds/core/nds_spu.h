/* Nintendo DS ARM7 Sound Processing Unit (M6: 16 channels, PCM8/16, IMA-ADPCM, PSG, Noise,
 * Sound Capture 0/1, and lock-free SPSC ring ready for Core-2 mixing/draining).
 * GPL-2.0-or-later. Written cleanly from GBATEK "DS Sound". */
#ifndef BB_NDS_SPU_H
#define BB_NDS_SPU_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NDS_SPU_CHANNELS      16u
#define NDS_SPU_CAPTURES      2u
#define NDS_SPU_SAMPLE_CYC    1024u   /* 33,513,982 Hz / 1024 = 32,728.5 Hz native DS DAC rate */
#define NDS_SPU_RING_FRAMES   4096u   /* power-of-2 lock-free SPSC stereo ring (~125 ms) */
#define NDS_SPU_RING_MASK     (NDS_SPU_RING_FRAMES - 1u)

typedef struct {
	uint32_t cnt;            /* SOUNDxCNT (0x04000400 + x*16) */
	uint32_t sad;            /* SOUNDxSAD (27-bit source address) */
	uint16_t tmr;            /* SOUNDxTMR (16-bit timer reload) */
	uint16_t pnt;            /* SOUNDxPNT (loop start in 32-bit words) */
	uint32_t len;            /* SOUNDxLEN (22-bit length in 32-bit words) */

	/* Active playback state */
	bool     running;
	uint32_t timer_acc;      /* master-cycle accumulator toward (0x10000 - tmr) * 2 */
	uint32_t byte_pos;       /* current byte offset from sad */
	uint8_t  adpcm_nibble;   /* 0 = low nibble, 1 = high nibble */
	bool     adpcm_loop_saved;
	int16_t  adpcm_sample;
	int8_t   adpcm_index;
	int16_t  adpcm_loop_sample;
	int8_t   adpcm_loop_index;
	uint8_t  psg_phase;      /* 0..7 for channels 8..13 */
	uint16_t noise_lfsr;     /* 15-bit LFSR for channels 14..15 */
	int16_t  cur_sample;     /* current raw signed 16-bit sample */
} nds_spu_ch;

typedef struct {
	uint8_t  cnt;            /* SNDCAPxCNT (0x04000508 / 0x04000509) */
	uint32_t dad;            /* SNDCAPxDAD (27-bit destination address) */
	uint16_t len;            /* SNDCAPxLEN (16-bit length in 32-bit words) */
	uint32_t byte_pos;       /* bytes written so far */
} nds_spu_cap;

typedef struct {
	nds_spu_ch  ch[NDS_SPU_CHANNELS];
	nds_spu_cap cap[NDS_SPU_CAPTURES];
	uint16_t    soundcnt;    /* 0x04000500 */
	uint16_t    soundbias;   /* 0x04000504 */
	uint32_t    sample_acc;  /* master cycles toward NDS_SPU_SAMPLE_CYC (1024) */
	int32_t     last_mix_l;  /* latest mixer L/R for Sound Capture */
	int32_t     last_mix_r;

	/* Lock-free SPSC stereo ring buffer (Core 0 producer -> Core 2 NDSP consumer) */
	int16_t     ring[NDS_SPU_RING_FRAMES * 2u];
	uint32_t    ring_wr;
	uint32_t    ring_rd;
	uint64_t    samples_produced;
	uint64_t    samples_dropped;

	/* Transient scheduler batching & active-channel tracking (rebuilt on reset/state load) */
	uint16_t    active_mask;     /* bitmask of running channels 0..15 */
	uint16_t    mix_mask;        /* bitmask of running or hold-enabled channels */
	bool        cap_active;      /* true when Sound Capture 0 or 1 is enabled */
	bool        non_main_src;    /* true when an active PCM/ADPCM channel reads outside Main RAM */
	uint32_t    pending_m;       /* deferred master cycles awaiting nds_spu_flush() */
} nds_spu;

struct bb_nds;

void nds_spu_reset(struct bb_nds *nds);
void nds_spu_sync_state(struct bb_nds *nds);
void nds_spu_defer(struct bb_nds *nds, uint32_t master_cycles);
void nds_spu_flush(struct bb_nds *nds);
uint32_t nds_spu_read_reg(const struct bb_nds *nds, uint32_t off, unsigned size);
void nds_spu_write_reg(struct bb_nds *nds, uint32_t off, uint32_t val, unsigned size);
void nds_spu_step(struct bb_nds *nds, uint32_t master_cycles);
uint32_t nds_spu_next_event(const struct bb_nds *nds);
void nds_spu_mix_sample(const struct bb_nds *nds, int16_t *out_l, int16_t *out_r,
                        int32_t *raw_mix_l, int32_t *raw_mix_r);
size_t nds_spu_read_samples(struct bb_nds *nds, int16_t *dst_stereo, size_t max_frames);
void nds_spu_clear_ring(struct bb_nds *nds);

#endif
