#include <string.h>

#include "fw_clip.h"
#include "fw_wav.h"

static uint16_t le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool fw_wav_load_stream(const fw_wav_reader *reader, unsigned target_rate,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc, bb_fw_clip *out)
{
	if (!reader || !reader->read || !reader->seek || !alloc || !dealloc || !out ||
	    (target_rate != BB_FW_CLIP_RATE && target_rate != BB_FW_CLIP_RATE_LOW))
		return false;
	memset(out, 0, sizeof(*out));
	if (reader->file_size < 44u || reader->file_size > BB_FW_WAV_MAX_BYTES)
		return false;

	uint8_t riff[12];
	if (!reader->seek(reader->ctx, 0) || reader->read(reader->ctx, riff, 12) != 12)
		return false;
	if (memcmp(riff, "RIFF", 4) || memcmp(riff + 8, "WAVE", 4))
		return false;
	uint32_t riff_size = le32(riff + 4);
	if (riff_size < 36u || (uint64_t)riff_size + 8u > reader->file_size)
		return false;
	size_t end_pos = (size_t)riff_size + 8u;

	bool have_fmt = false, have_data = false;
	unsigned channels = 0, src_rate = 0, block_align = 0;
	size_t data_off = 0, data_bytes = 0;

	size_t pos = 12;
	unsigned chunks = 0;
	while (pos + 8u <= end_pos && chunks < 64u) {
		++chunks;
		uint8_t hdr[8];
		if (!reader->seek(reader->ctx, pos) || reader->read(reader->ctx, hdr, 8) != 8)
			return false;
		uint32_t csize = le32(hdr + 4);
		if ((uint64_t)pos + 8u + csize > end_pos)
			return false; // Truncated chunk

		if (!memcmp(hdr, "fmt ", 4)) {
			if (csize < 16u)
				return false;
			uint8_t fmt[16];
			if (reader->read(reader->ctx, fmt, 16) != 16)
				return false;
			unsigned format_tag = le16(fmt + 0);
			channels = le16(fmt + 2);
			src_rate = le32(fmt + 4);
			block_align = le16(fmt + 12);
			unsigned bits = le16(fmt + 14);
			if (format_tag != 1u || (channels != 1u && channels != 2u) || bits != 16u ||
			    block_align != channels * 2u || src_rate < 8000u || src_rate > 96000u)
				return false;
			have_fmt = true;
		} else if (!memcmp(hdr, "data", 4)) {
			data_off = pos + 8u;
			data_bytes = csize;
			have_data = true;
			if (have_fmt)
				break;
		}
		size_t step = (size_t)csize + ((size_t)csize & 1u);
		if (pos + 8u + step < pos)
			return false;
		pos += 8u + step;
	}

	if (!have_fmt || !have_data || data_bytes < block_align || (data_bytes % block_align) != 0)
		return false;

	unsigned max_out = target_rate * BB_FW_CLIP_SECONDS;
	unsigned total_in_frames = (unsigned)(data_bytes / block_align);
	uint64_t want_in_frames = ((uint64_t)max_out * src_rate + target_rate - 1u) / target_rate + 2u;
	if (total_in_frames > want_in_frames)
		total_in_frames = (unsigned)want_in_frames;

	int16_t *dst = alloc((size_t)max_out * sizeof(int16_t));
	if (!dst)
		return false;
	if (!reader->seek(reader->ctx, data_off)) {
		dealloc(dst);
		return false;
	}

	// Stream and linearly resample into dst, capped strictly at max_out frames.
	uint8_t raw[2048];
	unsigned out_n = 0;
	uint64_t step_q16 = ((uint64_t)src_rate << 16) / target_rate;
	uint64_t frac_pos = 0;
	int16_t prev = 0;
	bool has_prev = false;

	unsigned left = total_in_frames;
	unsigned chunk_frames_max = (unsigned)(sizeof(raw) / block_align);
	while (left && out_n < max_out) {
		unsigned n = left < chunk_frames_max ? left : chunk_frames_max;
		size_t want_bytes = (size_t)n * block_align;
		if (reader->read(reader->ctx, raw, want_bytes) != want_bytes) {
			dealloc(dst);
			return false;
		}
		for (unsigned i = 0; i < n && out_n < max_out; ++i) {
			const uint8_t *p = raw + (size_t)i * block_align;
			int16_t s0 = (int16_t)le16(p);
			int16_t cur = channels == 2
				? (int16_t)(((int32_t)s0 + (int32_t)(int16_t)le16(p + 2)) >> 1)
				: s0;
			if (!has_prev) {
				prev = cur;
				has_prev = true;
				dst[out_n++] = cur;
				frac_pos = step_q16;
				continue;
			}
			while (frac_pos <= UINT64_C(0x10000) && out_n < max_out) {
				int64_t t = (int64_t)frac_pos;
				dst[out_n++] = (int16_t)((int64_t)prev + ((((int64_t)cur - (int64_t)prev) * t) >> 16));
				frac_pos += step_q16;
			}
			frac_pos -= UINT64_C(0x10000);
			prev = cur;
		}
		left -= n;
	}

	if (!out_n) {
		dealloc(dst);
		return false;
	}
	fw_clip_apply_fade(dst, out_n, target_rate);
	out->samples = dst;
	out->frames = out_n;
	out->rate = target_rate;
	out->score = fw_clip_rms(dst, out_n);
	return true;
}

typedef struct {
	const uint8_t *data;
	size_t size;
	size_t pos;
} mem_wav;

static size_t mem_read(void *ctx, void *dst, size_t bytes)
{
	mem_wav *m = ctx;
	if (m->pos >= m->size)
		return 0;
	size_t avail = m->size - m->pos;
	if (bytes > avail)
		bytes = avail;
	memcpy(dst, m->data + m->pos, bytes);
	m->pos += bytes;
	return bytes;
}

static bool mem_seek(void *ctx, size_t offset)
{
	mem_wav *m = ctx;
	if (offset > m->size)
		return false;
	m->pos = offset;
	return true;
}

bool fw_wav_load_memory(const uint8_t *data, size_t size, unsigned target_rate,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc, bb_fw_clip *out)
{
	if (!data)
		return false;
	mem_wav m = { data, size, 0 };
	fw_wav_reader r = { &m, mem_read, mem_seek, size };
	return fw_wav_load_stream(&r, target_rate, alloc, dealloc, out);
}
