#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fw_clip.h"
#include "fw_jpeg.h"
#include "fw_ps1_audio.h"
#include "fw_qr.h"
#include "fw_snapshot.h"
#include "fw_wav.h"
#include "qrcode.h"

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)(v >> 24);
}

static uint8_t *make_wav(unsigned rate, unsigned channels, unsigned bits, unsigned fmt_tag,
	const int16_t *pcm, unsigned frames, bool add_junk, size_t *size_out)
{
	size_t data_bytes = (size_t)frames * channels * (bits / 8u);
	size_t junk_bytes = add_junk ? 14u : 0u; // 8-byte hdr + 5-byte payload + 1 pad
	size_t total = 12u + 24u + junk_bytes + 8u + data_bytes;
	uint8_t *buf = calloc(1, total);
	assert(buf);
	memcpy(buf, "RIFF", 4);
	put32(buf + 4, (uint32_t)(total - 8u));
	memcpy(buf + 8, "WAVE", 4);
	size_t at = 12u;
	memcpy(buf + at, "fmt ", 4);
	put32(buf + at + 4, 16u);
	put16(buf + at + 8, (uint16_t)fmt_tag);
	put16(buf + at + 10, (uint16_t)channels);
	put32(buf + at + 12, rate);
	put32(buf + at + 16, rate * channels * (bits / 8u));
	put16(buf + at + 20, (uint16_t)(channels * (bits / 8u)));
	put16(buf + at + 22, (uint16_t)bits);
	at += 24u;
	if (add_junk) {
		memcpy(buf + at, "JUNK", 4);
		put32(buf + at + 4, 5u);
		memcpy(buf + at + 8, "hello", 5);
		at += 14u;
	}
	memcpy(buf + at, "data", 4);
	put32(buf + at + 4, (uint32_t)data_bytes);
	at += 8u;
	if (pcm && bits == 16) {
		for (size_t i = 0; i < (size_t)frames * channels; ++i)
			put16(buf + at + i * 2u, (uint16_t)pcm[i]);
	}
	*size_out = total;
	return buf;
}

static void test_wav_reader(void)
{
	// 1. Valid 44.1 kHz stereo WAV longer than 3 s -> downsampled to 22050 Hz mono, capped at 66150 frames.
	unsigned in_frames = 44100u * 4u;
	int16_t *stereo = malloc((size_t)in_frames * 2u * sizeof(int16_t));
	assert(stereo);
	for (unsigned i = 0; i < in_frames; ++i) {
		int16_t v = (int16_t)(12000.0 * sin(2.0 * 3.14159265 * 440.0 * i / 44100.0));
		stereo[2u * i] = v;
		stereo[2u * i + 1u] = v;
	}
	size_t wav_len = 0;
	uint8_t *wav = make_wav(44100u, 2u, 16u, 1u, stereo, in_frames, true, &wav_len);
	bb_fw_clip clip = {0};
	assert(fw_wav_load_memory(wav, wav_len, BB_FW_CLIP_RATE, malloc, free, &clip));
	assert(clip.samples != NULL);
	assert(clip.rate == BB_FW_CLIP_RATE);
	assert(clip.frames == BB_FW_CLIP_MAX_FRAMES);
	assert(clip.samples[0] == 0);
	assert(clip.samples[clip.frames - 1u] == 0);
	assert(fw_clip_rms(clip.samples + 5000, 10000) > 6000);
	// Fade-out tail must be much quieter than body.
	assert(fw_clip_rms(clip.samples + clip.frames - 500, 500) < fw_clip_rms(clip.samples + 5000, 5000) / 8u);
	free(clip.samples);

	// 2. 16 kHz target rate cap = 48000 frames.
	assert(fw_wav_load_memory(wav, wav_len, BB_FW_CLIP_RATE_LOW, malloc, free, &clip));
	assert(clip.frames == BB_FW_CLIP_RATE_LOW * 3u);
	free(clip.samples);

	// 3. Truncated WAV refused.
	assert(!fw_wav_load_memory(wav, wav_len - 100u, BB_FW_CLIP_RATE, malloc, free, &clip));
	// 4. Bad magic refused.
	wav[0] = 'X';
	assert(!fw_wav_load_memory(wav, wav_len, BB_FW_CLIP_RATE, malloc, free, &clip));
	free(wav);

	// 5. Non-PCM format tag (IEEE float = 3) refused.
	wav = make_wav(22050u, 1u, 16u, 3u, stereo, 22050u, false, &wav_len);
	assert(!fw_wav_load_memory(wav, wav_len, BB_FW_CLIP_RATE, malloc, free, &clip));
	free(wav);

	// 6. 8-bit WAV refused.
	wav = make_wav(22050u, 1u, 8u, 1u, NULL, 22050u, false, &wav_len);
	assert(!fw_wav_load_memory(wav, wav_len, BB_FW_CLIP_RATE, malloc, free, &clip));
	free(wav);

	// 7. Oversized WAV (> 16 MiB) refused via streaming reader.
	fw_wav_reader oversized = { NULL, NULL, NULL, BB_FW_WAV_MAX_BYTES + 1u };
	assert(!fw_wav_load_stream(&oversized, BB_FW_CLIP_RATE, malloc, free, &clip));

	// 8. Zero-length data chunk refused.
	wav = make_wav(22050u, 1u, 16u, 1u, stereo, 0u, false, &wav_len);
	assert(!fw_wav_load_memory(wav, wav_len, BB_FW_CLIP_RATE, malloc, free, &clip));
	free(wav);

	// 9. Regression (UBSan signed overflow): full-swing -32768 <-> 32767 upsampling from 8 kHz.
	int16_t swing[4000];
	for (unsigned i = 0; i < 4000u; ++i)
		swing[i] = (i & 1u) ? 32767 : -32768;
	wav = make_wav(8000u, 1u, 16u, 1u, swing, 4000u, false, &wav_len);
	assert(fw_wav_load_memory(wav, wav_len, BB_FW_CLIP_RATE, malloc, free, &clip));
	assert(clip.frames > 10000u && clip.frames <= BB_FW_CLIP_MAX_FRAMES);
	free(clip.samples);
	free(wav);
	free(stereo);
}

static void test_clip_length(unsigned tenths, bool gap, unsigned expected, unsigned count)
{
	unsigned rate = BB_FW_CLIP_RATE_LOW;
	unsigned frames = rate * tenths / 10;
	int16_t *source = malloc(frames * sizeof(*source));
	assert(source);
	for (unsigned i = 0; i < frames; ++i)
		source[i] = (gap && i >= rate * 17 / 10 && i < rate * 2) ? 0 :
			(i & 16 ? 9000 : -9000);
	fw_clip_collector col;
	bb_fw_clip_set set = {0};
	assert(fw_clip_collector_init(&col, rate, count, malloc, free));
	assert(fw_clip_collector_push(&col, source, frames, 1, rate));
	fw_clip_collector_finish(&col, &set);
	assert(set.count == count);
	for (unsigned i = 0; i < count; ++i) {
		const bb_fw_clip *clip = &set.clips[i];
		assert(clip->frames == rate * expected / 10);
		assert(clip->samples[clip->frames - 1] == 0);
		assert(clip->samples[clip->frames - rate / 5] != 0);
	}
	fw_clip_set_free(&set, free);
	free(source);
}

static void test_clip_slicer_and_fade(void)
{
	// Exact fade math on constant signal.
	unsigned rate = BB_FW_CLIP_RATE;
	unsigned n = rate * 3u;
	int16_t *buf = malloc(n * sizeof(int16_t));
	assert(buf);
	for (unsigned i = 0; i < n; ++i) buf[i] = 10000;
	assert(fw_clip_rms(buf, n) == 10000u);
	fw_clip_apply_fade(buf, n, rate);
	assert(buf[0] == 0);
	assert(buf[n / 2u] == 10000);
	assert(buf[n - 1u] == 0);
	// Monotonically non-increasing over the 150 ms fade-out tail.
	unsigned fade_out = (rate * BB_FW_CLIP_FADE_MS) / 1000u;
	for (unsigned i = n - fade_out + 1u; i < n; ++i)
		assert(buf[i] <= buf[i - 1u]);
	free(buf);

	// Build a 16-second stream: 1.5s silence + 3.2s 330Hz + 2.2s silence + 3.2s 550Hz + 2.2s silence + 3.2s 770Hz.
	unsigned total = 44100u * 16u;
	int16_t *stream = calloc(total * 2u, sizeof(int16_t));
	assert(stream);
	struct { unsigned s0, s1; double freq; } segs[3] = {
		{ 44100u * 3u / 2u, 44100u * 47u / 10u, 330.0 },
		{ 44100u * 7u,      44100u * 102u / 10u, 550.0 },
		{ 44100u * 125u / 10u, 44100u * 158u / 10u, 770.0 },
	};
	for (unsigned k = 0; k < 3u; ++k) {
		for (unsigned i = segs[k].s0; i < segs[k].s1 && i < total; ++i) {
			int16_t v = (int16_t)(9000.0 * sin(2.0 * 3.14159265 * segs[k].freq * i / 44100.0));
			stream[2u * i] = v;
			stream[2u * i + 1u] = v;
		}
	}

	// Run twice to verify deterministic output.
	bb_fw_clip_set run1 = {0}, run2 = {0};
	for (int r = 0; r < 2; ++r) {
		fw_clip_collector col;
		assert(fw_clip_collector_init(&col, BB_FW_CLIP_RATE, 3, malloc, free));
		for (unsigned at = 0; at < total; at += 1024u) {
			unsigned chunk = total - at < 1024u ? total - at : 1024u;
			assert(fw_clip_collector_push(&col, stream + at * 2u, chunk, 2, 44100u));
		}
		fw_clip_collector_finish(&col, r == 0 ? &run1 : &run2);
	}
	assert(run1.count == 3u);
	assert(run2.count == 3u);
	for (unsigned i = 0; i < 3u; ++i) {
		assert(run1.clips[i].frames == BB_FW_CLIP_MAX_FRAMES);
		assert(run1.clips[i].rate == BB_FW_CLIP_RATE);
		assert(run1.clips[i].frames == run2.clips[i].frames);
		assert(memcmp(run1.clips[i].samples, run2.clips[i].samples,
			run1.clips[i].frames * sizeof(int16_t)) == 0);
		assert(run1.clips[i].samples[0] == 0);
		assert(run1.clips[i].samples[run1.clips[i].frames - 1u] == 0);
		assert(fw_clip_rms(run1.clips[i].samples + 2000, 10000) > 2000);
	}
	fw_clip_set_free(&run1, free);
	fw_clip_set_free(&run2, free);

	// Pure silence yields 0 clips.
	memset(stream, 0, total * 2u * sizeof(int16_t));
	fw_clip_collector sil;
	assert(fw_clip_collector_init(&sil, BB_FW_CLIP_RATE, 3, malloc, free));
	assert(fw_clip_collector_push(&sil, stream, 44100u * 4u, 2, 44100u));
	fw_clip_collector_finish(&sil, &run1);
	assert(run1.count == 0u);
	fw_clip_set_free(&run1, free);

	// Regression (UBSan signed overflow): full-swing -32768 <-> 32767 upsampled in collector.
	int16_t swing[8000];
	for (unsigned i = 0; i < 8000u; ++i)
		swing[i] = (i & 1u) ? 32767 : -32768;
	fw_clip_collector full_col;
	assert(fw_clip_collector_init(&full_col, BB_FW_CLIP_RATE, 2, malloc, free));
	assert(fw_clip_collector_push(&full_col, swing, 8000u, 1, 8000u));
	fw_clip_collector_finish(&full_col, &run1);
	assert(run1.count == 1u);
	assert(run1.clips[0].frames >= BB_FW_CLIP_RATE / 2u);
	fw_clip_set_free(&run1, free);
	free(stream);
}

// --- Synthetic PS1 CD-DA & CD-XA disc fixtures ---
typedef struct {
	unsigned mode; // 0=cdda, 1=xa, 2=corrupt/empty, 3=xa with subdir before sibling dir/file
	bool cancel_after;
	unsigned reads;
} fake_disc;

static void put_iso_entry(uint8_t *sec, size_t *off, const char *name,
	uint32_t lba, uint32_t bytes, bool is_dir)
{
	size_t nlen = strlen(name);
	size_t rec = 33u + nlen;
	if (rec & 1u) ++rec;
	uint8_t *p = sec + *off;
	p[0] = (uint8_t)rec;
	put32(p + 2, lba);
	put32(p + 10, bytes);
	p[25] = is_dir ? 2u : 0u;
	p[32] = (uint8_t)nlen;
	memcpy(p + 33, name, nlen);
	*off += rec;
}

static void fill_xa_sector(uint8_t raw[2352], uint8_t file_num, uint8_t ch)
{
	raw[16] = raw[20] = file_num;
	raw[17] = raw[21] = ch;
	raw[18] = raw[22] = 0x64; // Real-time + Form 2 + Audio
	raw[19] = raw[23] = 0x00; // Mono, 37.8 kHz, 4-bit
	uint8_t *data = raw + 24;
	for (unsigned g = 0; g < 18u; ++g) {
		uint8_t *grp = data + g * 128u;
		for (unsigned u = 0; u < 8u; ++u)
			grp[4u + u] = 2u;
		for (unsigned s = 0; s < 28u; ++s) {
			uint8_t nib = ((s + ch * 3u) & 4u) ? 0x04u : 0x0cu;
			uint8_t pair = (uint8_t)(nib | (nib << 4));
			for (unsigned b = 0; b < 4u; ++b)
				grp[16u + s * 4u + b] = pair;
		}
	}
}

static int fd_tracks(void *ctx, uint8_t tn[2])
{
	fake_disc *d = ctx;
	tn[0] = 1;
	tn[1] = d->mode == 0 ? 3 : 1;
	return 0;
}

static void lba_to_msf(uint32_t lba, uint8_t msf[3])
{
	lba += 150u;
	msf[0] = (uint8_t)(lba / 4500u);
	msf[1] = (uint8_t)((lba / 75u) % 60u);
	msf[2] = (uint8_t)(lba % 75u);
}

static int fd_td(void *ctx, int tr, uint8_t msf[3])
{
	fake_disc *d = ctx;
	if (d->mode == 0) {
		if (tr == 1) lba_to_msf(0, msf);
		else if (tr == 2) lba_to_msf(100, msf);
		else if (tr == 3) lba_to_msf(900, msf);
		else lba_to_msf(1700, msf);
		return 0;
	}
	if (tr == 1) lba_to_msf(0, msf);
	else lba_to_msf(500, msf);
	return 0;
}

static bool fd_read_raw(void *ctx, uint32_t lba, uint8_t raw[2352])
{
	fake_disc *d = ctx;
	++d->reads;
	memset(raw, 0, 2352);
	if (d->mode == 0) {
		// CD-DA audio tracks starting at LBA 100 and 900.
		if (lba >= 100u) {
			double freq = lba >= 900u ? 660.0 : 440.0;
			uint32_t base = (lba - 100u) * 588u;
			for (unsigned i = 0; i < 588u; ++i) {
				int16_t v = (int16_t)(10000.0 * sin(2.0 * 3.14159265 * freq * (base + i) / 44100.0));
				put16(raw + i * 4u, (uint16_t)v);
				put16(raw + i * 4u + 2u, (uint16_t)v);
			}
		}
		return true;
	}
	if (d->mode == 2) {
		// Corrupt / data-only Mode 1 disc with no PVD or XA sectors.
		return true;
	}
	// Mode 1: Synthetic ISO9660 + Mode 2 Form 2 XA audio file "MUSIC.XA;1" at LBA 30..230.
	static const uint8_t sync[12] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
	memcpy(raw, sync, 12);
	raw[15] = 2; // Mode 2
	if (lba == 16u) {
		uint8_t *sec = raw + 24;
		memcpy(sec, "\1CD001\1", 7);
		sec[156] = 34;
		put32(sec + 156 + 2, 18u);   // root dir LBA
		put32(sec + 156 + 10, 2048u); // root dir size
		sec[156 + 25] = 2;
		return true;
	}
	if (lba == 18u) {
		uint8_t *sec = raw + 24;
		size_t off = 0;
		if (d->mode == 3) {
			// Subdirectory BEFORE sibling directory & sibling XA file to verify recursion
			// never clobbers the parent directory's 2 KiB sector buffer.
			put_iso_entry(sec, &off, "EMPTYDIR", 19u, 2048u, true);
			put_iso_entry(sec, &off, "AUDIO", 20u, 2048u, true);
			put_iso_entry(sec, &off, "MUSIC.XA;1", 120u, 80u * 2048u, false);
		} else {
			put_iso_entry(sec, &off, "MUSIC.XA;1", 30u, (d->mode == 4 ? 460u : 160u) * 2048u, false);
		}
		return true;
	}
	if (d->mode == 3 && lba == 19u) {
		// Non-zero dummy file inside EMPTYDIR so clobbering root's sector would hide siblings.
		uint8_t *sec = raw + 24;
		size_t off = 0;
		put_iso_entry(sec, &off, "DUMMY.BIN;1", 25u, 4096u, false);
		return true;
	}
	if (d->mode == 3 && lba == 20u) {
		uint8_t *sec = raw + 24;
		size_t off = 0;
		put_iso_entry(sec, &off, "SUB.XA;1", 30u, 80u * 2048u, false);
		return true;
	}
	if (d->mode == 3 && lba >= 30u && lba < 110u) {
		fill_xa_sector(raw, 1, 0);
		return true;
	}
	if (d->mode == 3 && lba >= 120u && lba < 200u) {
		fill_xa_sector(raw, 2, 1);
		return true;
	}
	if (d->mode == 4 && lba >= 30u && lba < 490u && (lba - 30u) % 16u < 3u) {
		fill_xa_sector(raw, 1, (lba - 30u) % 16u);
		return true;
	}
	if (d->mode == 1 && lba >= 30u && lba < 190u) {
		// Interleaved 2-channel 4-bit 37.8 kHz mono XA ADPCM audio sectors.
		fill_xa_sector(raw, 1, (uint8_t)((lba - 30u) & 1u));
		return true;
	}
	return true;
}

static bool fd_canceled(void *ctx)
{
	fake_disc *d = ctx;
	return d->cancel_after && d->reads >= 5u;
}

static void test_ps1_fast_audio(void)
{
	// 1. CD-DA multi-track fast path.
	fake_disc d = { .mode = 0 };
	fw_ps1_disc_io io = { &d, fd_tracks, fd_td, fd_read_raw, fd_canceled };
	bb_fw_clip_set set = {0};
	unsigned n = fw_ps1_extract_audio(&io, BB_FW_CLIP_RATE, 3, malloc, free, &set);
	assert(n == 2u);
	assert(set.fast_path);
	assert(!set.canceled);
	for (unsigned i = 0; i < n; ++i) {
		assert(set.clips[i].frames == BB_FW_CLIP_MAX_FRAMES);
		assert(set.clips[i].samples[0] == 0);
		assert(set.clips[i].samples[set.clips[i].frames - 1u] == 0);
		assert(fw_clip_rms(set.clips[i].samples + 2000, 10000) > 2000);
	}
	fw_clip_set_free(&set, free);

	// 2. CD-XA ADPCM direct decode fast path (2 interleaved channels -> 2 clips).
	d = (fake_disc){ .mode = 1 };
	n = fw_ps1_extract_audio(&io, BB_FW_CLIP_RATE, 3, malloc, free, &set);
	assert(n == 2u);
	assert(set.fast_path);
	assert(!set.canceled);
	for (unsigned i = 0; i < n; ++i) {
		assert(set.clips[i].frames >= BB_FW_CLIP_RATE / 2u);
		assert(set.clips[i].frames <= BB_FW_CLIP_MAX_FRAMES);
		assert(fw_clip_rms(set.clips[i].samples + 500, set.clips[i].frames - 1000) > 500);
	}
	fw_clip_set_free(&set, free);

	// Double-speed mono XA, one audio sector in 16. A 260-sector scan yields only 1.81 s.
	d = (fake_disc){ .mode = 4 };
	n = fw_ps1_extract_audio(&io, BB_FW_CLIP_RATE, 3, malloc, free, &set);
	assert(n == 3);
	for (unsigned i = 0; i < n; ++i)
		assert(set.clips[i].frames == BB_FW_CLIP_MAX_FRAMES);
	fw_clip_set_free(&set, free);

	// 3. Corrupt / non-XA disc -> 0 clips, clean fallback signal.
	d = (fake_disc){ .mode = 2 };
	n = fw_ps1_extract_audio(&io, BB_FW_CLIP_RATE, 3, malloc, free, &set);
	assert(n == 0u);
	assert(!set.fast_path);
	assert(!set.canceled);
	fw_clip_set_free(&set, free);

	// 4. Instant cancel honored.
	d = (fake_disc){ .mode = 0, .cancel_after = true };
	n = fw_ps1_extract_audio(&io, BB_FW_CLIP_RATE, 3, malloc, free, &set);
	assert(set.canceled);
	assert(d.reads <= 10u);
	fw_clip_set_free(&set, free);

	// 5. Regression: subdirectory BEFORE sibling directory & sibling XA file must not clobber parent sector.
	d = (fake_disc){ .mode = 3 };
	n = fw_ps1_extract_audio(&io, BB_FW_CLIP_RATE, 3, malloc, free, &set);
	assert(n == 2u);
	assert(set.fast_path);
	assert(!set.canceled);
	for (unsigned i = 0; i < n; ++i)
		assert(fw_clip_rms(set.clips[i].samples + 500, set.clips[i].frames - 1000) > 500);
	fw_clip_set_free(&set, free);
}

static void test_snapshot_and_icon(void)
{
	// 1. BBTHUMB1 format.
	unsigned w = 64, h = 48;
	size_t sz = 24u + (size_t)w * h * 2u;
	uint8_t *thm = calloc(1, sz);
	assert(thm);
	memcpy(thm, "BBTHUMB1", 8);
	put16(thm + 20, (uint16_t)w);
	put16(thm + 22, (uint16_t)h);
	for (unsigned i = 0; i < w * h; ++i)
		put16(thm + 24u + i * 2u, 0xf800u); // pure red RGB565
	uint16_t *px = NULL;
	unsigned ow = 0, oh = 0;
	assert(fw_snapshot_decode(thm, sz, 48, malloc, &px, &ow, &oh));
	assert(ow == 48 && oh == 36);
	assert(px[0] == 0xf800u && px[ow * oh - 1u] == 0xf800u);
	uint16_t icon[BB_FORWARDER_ICON_PIXELS];
	assert(fw_rgb565_to_icon(px, ow, oh, icon, true));
	assert(icon[0] == 0xf800u && icon[BB_FORWARDER_ICON_PIXELS - 1u] == 0xf800u);
	free(px);
	// Truncated refused.
	assert(!fw_snapshot_decode(thm, sz - 4u, 48, malloc, &px, &ow, &oh));
	free(thm);

	// 2. PS1 P3TH format.
	w = 256; h = 192;
	sz = 12u + (size_t)w * h * 2u;
	thm = calloc(1, sz);
	assert(thm);
	put32(thm, 0x48543350u);
	put16(thm + 4, (uint16_t)w);
	put16(thm + 6, (uint16_t)h);
	for (unsigned i = 0; i < w * h; ++i)
		put16(thm + 12u + i * 2u, 0x07e0u); // pure green RGB565
	assert(fw_snapshot_decode(thm, sz, 128, malloc, &px, &ow, &oh));
	assert(ow == 128 && oh == 96);
	assert(px[0] == 0x07e0u);
	free(px);
	free(thm);
}

static void test_qr_and_url(void)
{
	char url[FW_QR_MAX_TEXT], host[FW_QR_MAX_HOST];
	assert(fw_qr_validate_url("  HTTPS://CDN.Example.COM/art/cover.png  ", url, host));
	assert(strcmp(url, "https://CDN.Example.COM/art/cover.png") == 0);
	assert(strcmp(host, "cdn.example.com") == 0);
	assert(fw_qr_validate_url("http://192.0.2.5:8080/a.jpg", url, host));
	assert(strcmp(host, "192.0.2.5") == 0);
	assert(!fw_qr_validate_url("ftp://example.com/a.png", url, host));
	assert(!fw_qr_validate_url("javascript:alert(1)", url, host));
	assert(!fw_qr_validate_url("https://user:pass@example.com/a.png", url, host));
	assert(!fw_qr_validate_url("https://localhost/a.png", url, host));
	assert(!fw_qr_validate_url("https://example.com/has space.png", url, host));

	// Round-trip with BreadBox's own qr_encode() rendered onto a 320x240 RGB565 camera frame!
	const char *want = "https://example.com/boxart/game.png";
	uint8_t mods[QR_MAX_SIZE * QR_MAX_SIZE];
	int qsize = 0;
	assert(qr_encode(want, mods, &qsize) > 0);

	unsigned fw = 320, fh = 240;
	uint16_t *frame = malloc((size_t)fw * fh * sizeof(uint16_t));
	assert(frame);
	for (size_t i = 0; i < (size_t)fw * fh; ++i)
		frame[i] = 0xffffu; // white background

	unsigned scale = 5u;
	unsigned ox = (fw - (unsigned)qsize * scale) / 2u;
	unsigned oy = (fh - (unsigned)qsize * scale) / 2u;
	for (int y = 0; y < qsize; ++y) {
		for (int x = 0; x < qsize; ++x) {
			uint16_t col = mods[y * qsize + x] ? 0x0000u : 0xffffu;
			for (unsigned dy = 0; dy < scale; ++dy)
				for (unsigned dx = 0; dx < scale; ++dx)
					frame[(oy + (unsigned)y * scale + dy) * fw + (ox + (unsigned)x * scale + dx)] = col;
		}
	}
	// Flip 2 data modules to prove GF(256) Reed-Solomon error correction recovers cleanly!
	for (unsigned k = 0; k < 2u; ++k) {
		unsigned gx = (unsigned)(qsize - 3 - (int)k), gy = (unsigned)(qsize - 5);
		uint16_t col = mods[gy * (unsigned)qsize + gx] ? 0xffffu : 0x0000u;
		for (unsigned dy = 0; dy < scale; ++dy)
			for (unsigned dx = 0; dx < scale; ++dx)
				frame[(oy + gy * scale + dy) * fw + (ox + gx * scale + dx)] = col;
	}

	char decoded[FW_QR_MAX_TEXT] = {0};
	assert(fw_qr_decode_rgb565(frame, fw, fh, malloc, free, decoded));
	assert(strcmp(decoded, want) == 0);
	assert(fw_qr_validate_url(decoded, url, host));
	assert(strcmp(host, "example.com") == 0);
	free(frame);
}

static void test_jpeg_rejects_bad(void)
{
	uint16_t *px = NULL;
	unsigned w = 0, h = 0;
	uint8_t bad[16] = { 0xff, 0xd8, 0xff, 0xc2, 0, 8, 8, 0, 8, 0, 8, 1, 0xff, 0xd9 };
	assert(!fw_jpeg_decode_rgb565(bad, sizeof(bad), 128, malloc, free, &px, &w, &h));
	assert(!fw_jpeg_decode_rgb565((const uint8_t *)"not a jpeg", 10, 128, malloc, free, &px, &w, &h));
	// Minimal valid 8x8 grayscale baseline JPEG (SOI, DQT, SOF0, DHT DC+AC, SOS, EOI).
	static const uint8_t mini_jpg[] = {
		0xff,0xd8,
		0xff,0xdb, 0x00,0x43, 0x00,
		1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
		1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
		0xff,0xc0, 0x00,0x0b, 0x08, 0x00,0x08, 0x00,0x08, 0x01, 0x01,0x11,0x00,
		0xff,0xc4, 0x00,0x14, 0x00, 1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0x00,
		0xff,0xc4, 0x00,0x14, 0x10, 1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0x00,
		0xff,0xda, 0x00,0x08, 0x01, 0x01,0x00, 0x00,0x3f,0x00,
		0x00, 0x00,
		0xff,0xd9,
	};
	assert(fw_jpeg_decode_rgb565(mini_jpg, sizeof(mini_jpg), 128, malloc, free, &px, &w, &h));
	assert(w == 8 && h == 8 && px != NULL);
	free(px);

	// Regression: truncated JPEGs (missing entropy bytes or premature EOI) must fail cleanly.
	assert(!fw_jpeg_decode_rgb565(mini_jpg, sizeof(mini_jpg) - 4u, 128, malloc, free, &px, &w, &h));
	// 40x8 (5 MCUs = 10 bits = 2 entropy bytes): valid with 2 bytes, fails when truncated to 1 byte.
	static const uint8_t multi_jpg[] = {
		0xff,0xd8,
		0xff,0xdb, 0x00,0x43, 0x00,
		1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
		1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
		0xff,0xc0, 0x00,0x0b, 0x08, 0x00,0x08, 0x00,0x28, 0x01, 0x01,0x11,0x00,
		0xff,0xc4, 0x00,0x14, 0x00, 1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0x00,
		0xff,0xc4, 0x00,0x14, 0x10, 1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0x00,
		0xff,0xda, 0x00,0x08, 0x01, 0x01,0x00, 0x00,0x3f,0x00,
		0x00, 0x00,
		0xff,0xd9,
	};
	assert(fw_jpeg_decode_rgb565(multi_jpg, sizeof(multi_jpg), 128, malloc, free, &px, &w, &h));
	assert(w == 40 && h == 8 && px != NULL);
	free(px);
	// Truncated mid-scan (only 1 entropy byte for 5 MCUs) -> must fail.
	assert(!fw_jpeg_decode_rgb565(multi_jpg, sizeof(multi_jpg) - 3u, 128, malloc, free, &px, &w, &h));
	// Premature EOI after 1 entropy byte -> must fail.
	uint8_t early_eoi[sizeof(multi_jpg) - 1u];
	memcpy(early_eoi, multi_jpg, sizeof(multi_jpg) - 3u);
	early_eoi[sizeof(early_eoi) - 2u] = 0xff;
	early_eoi[sizeof(early_eoi) - 1u] = 0xd9;
	assert(!fw_jpeg_decode_rgb565(early_eoi, sizeof(early_eoi), 128, malloc, free, &px, &w, &h));
}

int main(void)
{
	test_wav_reader();
	test_clip_length(50, false, 30, 1);
	test_clip_length(22, false, 22, 1);
	test_clip_length(30, true, 30, 1);
	test_clip_length(120, false, 30, 3);
	test_clip_slicer_and_fade();
	test_ps1_fast_audio();
	test_snapshot_and_icon();
	test_qr_and_url();
	test_jpeg_rejects_bad();
	printf("forwarder media tests (WAV, clip slicer, PS1 CD-DA/XA, snapshot, QR, JPEG) PASS\n");
	return 0;
}
