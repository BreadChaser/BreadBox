#include <string.h>

#include "fw_clip.h"
#include "fw_ps1_audio.h"

enum {
	CDDA_FRAMES_PER_SECTOR = 588,   // 2352 bytes / 4 bytes per stereo PCM16 frame
	CDDA_RATE = 44100,
	CDDA_SECTORS_3S = 225,          // 3.0 s @ 75 sectors/sec
	XA_SOUND_GROUPS = 18,
	XA_DIR_BUDGET = 48,
	XA_WALK_LIMIT = 150u * BB_FW_CLIP_SECONDS + 75u,
	XA_SCAN_SECTOR_BUDGET = 3u * (XA_WALK_LIMIT + 32u),
	XA_MAX_CANDIDATES = 8,
};

static uint32_t msf_to_lba(const uint8_t msf[3])
{
	uint32_t s = ((uint32_t)msf[0] * 60u + msf[1]) * 75u + msf[2];
	return s >= 150u ? s - 150u : 0;
}

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int16_t le16s(const uint8_t *p)
{
	return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int16_t clamp16(int32_t v)
{
	if (v > 32767) return 32767;
	if (v < -32768) return -32768;
	return (int16_t)v;
}

// Decode one 2352-byte Mode 2 Form 2 XA audio sector into mono PCM16.
// Returns number of output samples (at 37800 or 18900 Hz) written to out_mono.
typedef struct {
	int32_t prev1[2];
	int32_t prev2[2];
} xa_state;

static const int8_t xa_k0[4] = { 0, 60, 115, 98 };
static const int8_t xa_k1[4] = { 0, 0, -52, -55 };

static bool is_xa_audio_sector(const uint8_t raw[2352])
{
	static const uint8_t sync[12] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
	if (memcmp(raw, sync, 12) || raw[15] != 2)
		return false;
	// Subheader copies must agree; Form 2 (0x20) + Audio (0x04), not Video (0x02).
	if (memcmp(raw + 16, raw + 20, 4))
		return false;
	uint8_t submode = raw[18];
	return (submode & 0x26u) == 0x24u;
}

static unsigned decode_xa_sector(const uint8_t raw[2352], xa_state *st,
	int16_t out_mono[XA_SOUND_GROUPS * 28 * 8], unsigned *rate_out)
{
	uint8_t coding = raw[19];
	bool stereo = (coding & 0x01u) != 0;
	bool half_rate = (coding & 0x04u) != 0;
	bool bits8 = (coding & 0x10u) != 0;
	*rate_out = half_rate ? 18900u : 37800u;

	const uint8_t *data = raw + 24;
	unsigned out_n = 0;
	unsigned units = bits8 ? 4u : 8u;

	for (unsigned g = 0; g < XA_SOUND_GROUPS; ++g) {
		const uint8_t *grp = data + g * 128u;
		int16_t unit_buf[8][28];
		for (unsigned u = 0; u < units; ++u) {
			uint8_t param = grp[4u + u];
			unsigned shift = param & 0x0fu;
			if (shift > 12u)
				shift = 9u;
			unsigned filt = (param >> 4) & 0x03u;
			int32_t k0 = xa_k0[filt], k1 = xa_k1[filt];
			unsigned ch = stereo ? (u & 1u) : 0u;
			int32_t s1 = st->prev1[ch], s2 = st->prev2[ch];
			for (unsigned s = 0; s < 28u; ++s) {
				int32_t sample;
				if (bits8) {
					int8_t b = (int8_t)grp[16u + s * 4u + u];
					sample = ((int32_t)b * 256) >> shift;
				} else {
					uint8_t byte = grp[16u + s * 4u + (u >> 1)];
					int32_t nib = (u & 1u) ? (byte >> 4) : (byte & 0x0fu);
					if (nib & 8) nib -= 16;
					sample = (nib * 4096) >> shift;
				}
				int32_t pred = (s1 * k0 + s2 * k1 + 32) >> 6;
				int32_t val = clamp16(sample + pred);
				unit_buf[u][s] = (int16_t)val;
				s2 = s1;
				s1 = val;
			}
			st->prev1[ch] = s1;
			st->prev2[ch] = s2;
		}
		if (stereo) {
			for (unsigned u = 0; u < units; u += 2u) {
				for (unsigned s = 0; s < 28u; ++s)
					out_mono[out_n++] = (int16_t)(((int32_t)unit_buf[u][s] + (int32_t)unit_buf[u + 1u][s]) >> 1);
			}
		} else {
			for (unsigned u = 0; u < units; ++u) {
				for (unsigned s = 0; s < 28u; ++s)
					out_mono[out_n++] = unit_buf[u][s];
			}
		}
	}
	return out_n;
}

static bool probe_cdda_slice(const fw_ps1_disc_io *io, uint32_t start_lba, uint32_t end_lba,
	fw_clip_collector *col, uint8_t raw[2352], int16_t pcm[CDDA_FRAMES_PER_SECTOR * 2])
{
	if (end_lba <= start_lba + 40u)
		return false;
	// Check 12 sectors (0.16 s) first to skip silent lead-ins cheaply.
	uint32_t probe_n = end_lba - start_lba < 12u ? end_lba - start_lba : 12u;
	uint64_t energy = 0;
	unsigned samples = 0;
	for (uint32_t s = 0; s < probe_n; ++s) {
		if (io->canceled && io->canceled(io->ctx))
			return false;
		if (!io->read_raw(io->ctx, start_lba + s, raw))
			return false;
		for (unsigned i = 0; i < CDDA_FRAMES_PER_SECTOR; ++i) {
			int32_t l = le16s(raw + i * 4u);
			int32_t r = le16s(raw + i * 4u + 2u);
			int32_t m = (l + r) >> 1;
			energy += (uint64_t)(m * m);
			++samples;
		}
	}
	if (!samples || energy / samples < (uint64_t)FW_CLIP_SILENCE_RMS * FW_CLIP_SILENCE_RMS)
		return false;

	fw_clip_collector_break(col);
	uint32_t count = end_lba - start_lba;
	if (count > CDDA_SECTORS_3S + 8u)
		count = CDDA_SECTORS_3S + 8u;
	for (uint32_t s = 0; s < count; ++s) {
		if (io->canceled && io->canceled(io->ctx))
			return false;
		if (!io->read_raw(io->ctx, start_lba + s, raw))
			break;
		for (unsigned i = 0; i < CDDA_FRAMES_PER_SECTOR; ++i) {
			pcm[2u * i] = le16s(raw + i * 4u);
			pcm[2u * i + 1u] = le16s(raw + i * 4u + 2u);
		}
		fw_clip_collector_push(col, pcm, CDDA_FRAMES_PER_SECTOR, 2, CDDA_RATE);
	}
	fw_clip_collector_break(col);
	return true;
}

static void scan_cdda_tracks(const fw_ps1_disc_io *io, uint8_t last_track,
	fw_clip_collector *col, uint8_t raw[2352], int16_t pcm[CDDA_FRAMES_PER_SECTOR * 2])
{
	if (last_track < 2)
		return;
	unsigned max_tracks = last_track - 1u;
	if (max_tracks > 8u)
		max_tracks = 8u;

	for (unsigned idx = 0; idx < max_tracks && col->count < col->max_clips; ++idx) {
		if (io->canceled && io->canceled(io->ctx))
			return;
		int tr = 2 + (int)idx;
		uint8_t s_msf[3], e_msf[3];
		if (io->track_time(io->ctx, tr, s_msf) ||
		    io->track_time(io->ctx, tr < (int)last_track ? tr + 1 : 0, e_msf))
			continue;
		uint32_t t0 = msf_to_lba(s_msf), t1 = msf_to_lba(e_msf);
		if (t1 <= t0 + 180u)
			continue;
		// Skip 2-second pregap (150 sectors), probe 2s / 20% / 45% offsets.
		uint32_t base = t0 + 150u;
		uint32_t len = t1 - base;
		uint32_t offsets[3] = { 0, len / 5u, (len * 9u) / 20u };
		for (unsigned p = 0; p < 3u && col->count < col->max_clips; ++p) {
			if (probe_cdda_slice(io, base + offsets[p], t1, col, raw, pcm))
				break; // One representative clip per audio track for variety
		}
	}
}

typedef struct {
	uint32_t lba;
	uint32_t sectors;
} xa_file;

static bool has_xa_ext(const uint8_t *name, size_t len)
{
	if (len >= 2 && name[len - 2] == ';' && name[len - 1] == '1')
		len -= 2;
	if (len < 3)
		return false;
	const uint8_t *ext = name + len - 3;
	char u[3];
	for (unsigned i = 0; i < 3; ++i)
		u[i] = (char)(ext[i] >= 'a' && ext[i] <= 'z' ? ext[i] - 'a' + 'A' : ext[i]);
	if (len >= 4 && name[len - 4] == '.') {
		if (!memcmp(u, "STR", 3) || !memcmp(u, "AUD", 3))
			return true;
	}
	if (len >= 3 && name[len - 3] == '.') {
		char a = (char)(name[len - 2] >= 'a' && name[len - 2] <= 'z' ? name[len - 2] - 'a' + 'A' : name[len - 2]);
		char b = (char)(name[len - 1] >= 'a' && name[len - 1] <= 'z' ? name[len - 1] - 'a' + 'A' : name[len - 1]);
		if (a == 'X' && b == 'A')
			return true;
	}
	return false;
}

static bool read_data_sector(const fw_ps1_disc_io *io, uint32_t lba, uint8_t raw[2352], uint8_t out[2048])
{
	if (!io->read_raw(io->ctx, lba, raw))
		return false;
	unsigned off = raw[15] == 1 && raw[0] == 0 && raw[1] == 0xff ? 16u : 24u;
	memcpy(out, raw + off, 2048);
	return true;
}

static void collect_xa_files(const fw_ps1_disc_io *io, uint32_t track_len, uint32_t dir_lba,
	uint32_t dir_bytes, unsigned depth, unsigned *dir_budget, xa_file files[XA_MAX_CANDIDATES],
	unsigned *nfiles, uint8_t raw[2352], uint8_t sec_levels[3][2048])
{
	if (depth > 2 || !dir_bytes || dir_bytes > 65536u || dir_lba >= track_len)
		return;
	uint8_t *sec = sec_levels[depth];
	uint32_t nsec = (dir_bytes + 2047u) / 2048u;
	for (uint32_t s = 0; s < nsec && *dir_budget && *nfiles < XA_MAX_CANDIDATES; ++s) {
		if (io->canceled && io->canceled(io->ctx))
			return;
		--*dir_budget;
		if (!read_data_sector(io, dir_lba + s, raw, sec))
			return;
		size_t lim = dir_bytes - s * 2048u < 2048u ? dir_bytes - s * 2048u : 2048u;
		for (size_t i = 0; i < lim && sec[i]; i += sec[i]) {
			const uint8_t *p = sec + i;
			if (p[0] < 34 || p[0] > lim - i || p[32] > p[0] - 33)
				break;
			if (p[32] == 1 && (p[33] == 0 || p[33] == 1))
				continue;
			uint32_t lba = le32(p + 2);
			uint32_t bytes = le32(p + 10);
			bool is_dir = (p[25] & 2u) != 0;
			if (is_dir) {
				if (depth < 2)
					collect_xa_files(io, track_len, lba, bytes, depth + 1,
						dir_budget, files, nfiles, raw, sec_levels);
			} else if (bytes >= 2048u * 16u && lba < track_len && has_xa_ext(p + 33, p[32])) {
				uint32_t fsec = (bytes + 2047u) / 2048u;
				if (fsec > track_len - lba)
					fsec = track_len - lba;
				files[(*nfiles)++] = (xa_file){ lba, fsec };
				if (*nfiles >= XA_MAX_CANDIDATES)
					return;
			}
		}
	}
}

static void scan_xa_audio(const fw_ps1_disc_io *io, uint32_t track_len, fw_clip_collector *col,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc,
	uint8_t raw[2352], int16_t mono[XA_SOUND_GROUPS * 28 * 8])
{
	uint8_t (*sec_levels)[2048] = alloc(3u * 2048u);
	if (!sec_levels)
		return;
	if (track_len <= 16u || !read_data_sector(io, 16u, raw, sec_levels[0]) ||
	    memcmp(sec_levels[0], "\1CD001\1", 7) || sec_levels[0][156] < 34) {
		dealloc(sec_levels);
		return;
	}

	uint32_t root_lba = le32(sec_levels[0] + 156 + 2);
	uint32_t root_bytes = le32(sec_levels[0] + 156 + 10);
	xa_file files[XA_MAX_CANDIDATES];
	unsigned nfiles = 0, dir_budget = XA_DIR_BUDGET;
	collect_xa_files(io, track_len, root_lba, root_bytes, 0, &dir_budget, files, &nfiles, raw, sec_levels);
	dealloc(sec_levels);

	unsigned budget = XA_SCAN_SECTOR_BUDGET;
	for (unsigned f = 0; f < nfiles && col->count < col->max_clips && budget; ++f) {
		uint32_t f_lba = files[f].lba, f_sec = files[f].sectors;
		// Probe first 32 sectors to find distinct XA audio (file_num, channel) streams.
		uint8_t ch_file[3], ch_id[3];
		unsigned nch = 0;
		unsigned probe = f_sec < 32u ? f_sec : 32u;
		for (unsigned s = 0; s < probe && budget && nch < 3u; ++s) {
			if (io->canceled && io->canceled(io->ctx))
				return;
			--budget;
			if (!io->read_raw(io->ctx, f_lba + s, raw) || !is_xa_audio_sector(raw))
				continue;
			bool seen = false;
			for (unsigned k = 0; k < nch; ++k)
				if (ch_file[k] == raw[16] && ch_id[k] == raw[17])
					seen = true;
			if (!seen) {
				ch_file[nch] = raw[16];
				ch_id[nch] = raw[17];
				++nch;
			}
		}
		for (unsigned c = 0; c < nch && col->count < col->max_clips && budget; ++c) {
			xa_state st = {0};
			fw_clip_collector_break(col);
			unsigned before = col->count;
			// Double-speed XA can interleave 150 sectors/s. Stop on a full
			// clip, with half a second of headroom for leading silence.
			unsigned max_walk = f_sec < XA_WALK_LIMIT ? f_sec : XA_WALK_LIMIT;
			for (unsigned s = 0; s < max_walk && budget && col->count == before; ++s) {
				if (io->canceled && io->canceled(io->ctx))
					return;
				--budget;
				if (!io->read_raw(io->ctx, f_lba + s, raw) || !is_xa_audio_sector(raw))
					continue;
				if (raw[16] != ch_file[c] || raw[17] != ch_id[c])
					continue;
				unsigned rate = 37800u;
				unsigned n = decode_xa_sector(raw, &st, mono, &rate);
				if (n)
					fw_clip_collector_push(col, mono, n, 1, rate);
			}
			fw_clip_collector_break(col);
		}
	}
}

unsigned fw_ps1_extract_audio(const fw_ps1_disc_io *io, unsigned target_rate, unsigned max_clips,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc, bb_fw_clip_set *out)
{
	if (!io || !io->tracks || !io->track_time || !io->read_raw || !out)
		return 0;
	memset(out, 0, sizeof(*out));
	uint8_t tn[2], t1_msf[3], t1_end_msf[3];
	if (io->tracks(io->ctx, tn) || tn[0] != 1 || tn[1] < 1 || tn[1] > 99)
		return 0;
	if (io->track_time(io->ctx, 1, t1_msf) ||
	    io->track_time(io->ctx, tn[1] > 1 ? 2 : 0, t1_end_msf))
		return 0;

	fw_clip_collector col;
	if (!fw_clip_collector_init(&col, target_rate, max_clips, alloc, dealloc))
		return 0;

	uint8_t *raw = alloc(2352);
	int16_t *scratch = alloc(XA_SOUND_GROUPS * 28u * 8u * sizeof(int16_t));
	if (raw && scratch) {
		scan_cdda_tracks(io, tn[1], &col, raw, scratch);
		if (col.count < col.max_clips && !(io->canceled && io->canceled(io->ctx))) {
			uint32_t t1_start = msf_to_lba(t1_msf);
			uint32_t t1_end = msf_to_lba(t1_end_msf);
			if (t1_end > t1_start)
				scan_xa_audio(io, t1_end - t1_start, &col, alloc, dealloc, raw, scratch);
		}
	}
	if (scratch) dealloc(scratch);
	if (raw) dealloc(raw);

	bool was_canceled = io->canceled && io->canceled(io->ctx);
	fw_clip_collector_finish(&col, out);
	out->canceled = was_canceled;
	out->fast_path = out->count > 0;
	return out->count;
}
