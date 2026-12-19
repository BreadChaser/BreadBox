#include <string.h>

#include "fw_clip.h"

static uint32_t isqrt64(uint64_t x)
{
	uint64_t bit = UINT64_C(1) << 62;
	uint64_t res = 0;
	while (bit > x)
		bit >>= 2;
	while (bit) {
		if (x >= res + bit) {
			x -= res + bit;
			res = (res >> 1) + bit;
		} else {
			res >>= 1;
		}
		bit >>= 2;
	}
	return (uint32_t)res;
}

uint32_t fw_clip_rms(const int16_t *samples, unsigned frames)
{
	if (!samples || !frames)
		return 0;
	uint64_t sum = 0;
	for (unsigned i = 0; i < frames; ++i) {
		int32_t s = samples[i];
		sum += (uint64_t)(s * s);
	}
	return isqrt64(sum / frames);
}

static unsigned clip_score(const int16_t *samples, unsigned frames)
{
	if (!samples || frames < 2)
		return 0;
	uint32_t rms = fw_clip_rms(samples, frames);
	if (rms < FW_CLIP_SILENCE_RMS)
		return 0;
	// Reward musical variation over a flat hum or DC offset.
	uint64_t diff_sum = 0;
	unsigned step = frames > 4096 ? frames / 4096 : 1;
	unsigned count = 0;
	for (unsigned i = step; i < frames; i += step) {
		int32_t d = (int32_t)samples[i] - (int32_t)samples[i - step];
		diff_sum += (uint64_t)(d < 0 ? -d : d);
		++count;
	}
	uint32_t flux = count ? (uint32_t)(diff_sum / count) : 0;
	return rms + (flux >> 1);
}

void fw_clip_normalize(int16_t *samples, unsigned frames)
{
	if (!samples || !frames)
		return;
	int32_t peak = 0;
	for (unsigned i = 0; i < frames; ++i) {
		int32_t a = samples[i] < 0 ? -(int32_t)samples[i] : (int32_t)samples[i];
		if (a > peak)
			peak = a;
	}
	// Only boost genuinely quiet clips; never amplify near-silent noise.
	if (peak < FW_CLIP_SILENCE_RMS * 2 || peak >= 12000)
		return;
	int32_t gain_q8 = (24000 * 256) / peak;
	if (gain_q8 > 4 * 256)
		gain_q8 = 4 * 256;
	for (unsigned i = 0; i < frames; ++i) {
		int32_t v = ((int32_t)samples[i] * gain_q8) >> 8;
		if (v > 32767)
			v = 32767;
		else if (v < -32768)
			v = -32768;
		samples[i] = (int16_t)v;
	}
}

void fw_clip_apply_fade(int16_t *samples, unsigned frames, unsigned rate)
{
	if (!samples || !frames || !rate)
		return;
	// Tiny 5 ms linear fade-in avoids clicks at sample 0.
	unsigned fade_in = (rate * 5u) / 1000u;
	if (fade_in > frames / 8u)
		fade_in = frames / 8u;
	for (unsigned i = 0; i < fade_in; ++i) {
		int32_t s = samples[i];
		samples[i] = (int16_t)((s * (int32_t)i) / (int32_t)fade_in);
	}

	// Smooth 150 ms cubic S-curve fade-out (3*u^2 - 2*u^3) reaching exact 0 at last frame.
	unsigned fade_out = (rate * BB_FW_CLIP_FADE_MS) / 1000u;
	if (fade_out > frames / 2u)
		fade_out = frames / 2u;
	if (!fade_out)
		return;
	unsigned start = frames - fade_out;
	for (unsigned i = 0; i < fade_out; ++i) {
		unsigned rem = fade_out - 1u - i;
		uint64_t num = (uint64_t)rem * rem * (3u * (uint64_t)fade_out - 2u * (uint64_t)rem);
		uint64_t den = (uint64_t)fade_out * fade_out * fade_out;
		int32_t gain_q15 = (int32_t)((num * 32768u) / den);
		int32_t s = samples[start + i];
		samples[start + i] = (int16_t)((s * gain_q15) >> 15);
	}
	samples[frames - 1u] = 0;
}

bool fw_clip_collector_init(fw_clip_collector *c, unsigned target_rate, unsigned max_clips,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc)
{
	if (!c || !alloc || !dealloc ||
	    (target_rate != BB_FW_CLIP_RATE && target_rate != BB_FW_CLIP_RATE_LOW) ||
	    !max_clips || max_clips > BB_FW_CLIP_MAX_SLOTS)
		return false;
	memset(c, 0, sizeof(*c));
	c->target_rate = target_rate;
	c->max_clips = max_clips;
	c->max_frames = target_rate * BB_FW_CLIP_SECONDS;
	c->min_frames = (target_rate * FW_CLIP_MIN_MS) / 1000u;
	c->gap_frames = target_rate; // Leave room for three full clips in a 12 s capture.
	c->alloc = alloc;
	c->dealloc = dealloc;
	c->stage = alloc((size_t)c->max_frames * sizeof(int16_t));
	return c->stage != NULL;
}

static void commit_stage(fw_clip_collector *c)
{
	if (!c->stage_active || c->stage_len < c->min_frames) {
		c->stage_active = false;
		c->stage_len = 0;
		return;
	}
	unsigned frames = c->stage_len > c->max_frames ? c->max_frames : c->stage_len;
	unsigned score = clip_score(c->stage, frames);
	if (score) {
		int target = -1;
		if (c->count < c->max_clips) {
			target = (int)c->count;
		} else {
			unsigned low_i = 0;
			for (unsigned i = 1; i < c->count; ++i)
				if (c->clips[i].score < c->clips[low_i].score)
					low_i = i;
			if (score > (c->clips[low_i].score * 3u) / 2u)
				target = (int)low_i;
		}
		if (target >= 0) {
			int16_t *buf = c->clips[target].samples;
			if (!buf)
				buf = c->alloc((size_t)c->max_frames * sizeof(int16_t));
			if (buf) {
				memcpy(buf, c->stage, (size_t)frames * sizeof(int16_t));
				c->clips[target].samples = buf;
				c->clips[target].frames = frames;
				c->clips[target].rate = c->target_rate;
				c->clips[target].score = score;
				if ((unsigned)target == c->count)
					++c->count;
				c->gap_left = c->gap_frames;
			}
		}
	}
	c->stage_active = false;
	c->stage_len = 0;
}

void fw_clip_collector_break(fw_clip_collector *c)
{
	if (!c)
		return;
	commit_stage(c);
	c->src_rate = 0;
	c->frac_pos = 0;
	c->has_prev = false;
	c->win_energy = 0;
	c->win_count = 0;
	c->gap_left = 0;
}

static void feed_output_sample(fw_clip_collector *c, int16_t sample)
{
	++c->total_out_frames;
	if (c->gap_left) {
		--c->gap_left;
		return;
	}
	if (c->stage_active) {
		c->stage[c->stage_len++] = sample;
		if (c->stage_len >= c->max_frames)
			commit_stage(c);
		return;
	}
	// Accumulate 50 ms RMS window to skip leading silence cleanly.
	unsigned win_len = c->target_rate / 20u;
	if (c->stage_len < win_len)
		c->stage[c->stage_len++] = sample;
	int32_t s = sample;
	c->win_energy += (uint64_t)(s * s);
	++c->win_count;
	if (c->win_count >= win_len) {
		uint32_t rms = isqrt64(c->win_energy / c->win_count);
		c->win_energy = 0;
		c->win_count = 0;
		if (rms >= FW_CLIP_SILENCE_RMS) {
			c->stage_active = true;
		} else {
			c->stage_len = 0;
		}
	}
}

bool fw_clip_collector_push(fw_clip_collector *c, const int16_t *pcm, unsigned frames,
	unsigned channels, unsigned src_rate)
{
	if (!c || !c->stage || !pcm || !frames || (channels != 1 && channels != 2) ||
	    src_rate < 8000u || src_rate > 96000u)
		return false;

	if (c->src_rate != src_rate) {
		c->src_rate = src_rate;
		c->frac_pos = 0;
		c->has_prev = false;
	}

	uint64_t step_q16 = ((uint64_t)src_rate << 16) / c->target_rate;
	for (unsigned i = 0; i < frames; ++i) {
		int16_t cur = channels == 2
			? (int16_t)(((int32_t)pcm[2u * i] + (int32_t)pcm[2u * i + 1u]) >> 1)
			: pcm[i];
		if (!c->has_prev) {
			c->prev_sample = cur;
			c->has_prev = true;
			feed_output_sample(c, cur);
			c->frac_pos = step_q16;
			continue;
		}
		while (c->frac_pos <= UINT64_C(0x10000)) {
			int64_t t = (int64_t)c->frac_pos;
			int64_t a = c->prev_sample;
			int64_t b = cur;
			int16_t out = (int16_t)(a + (((b - a) * t) >> 16));
			feed_output_sample(c, out);
			c->frac_pos += step_q16;
		}
		c->frac_pos -= UINT64_C(0x10000);
		c->prev_sample = cur;
	}
	return true;
}

bool fw_clip_collector_enough(const fw_clip_collector *c)
{
	if (!c)
		return true;
	// Stop early once we have a full set of distinct clips and >= 14 s of audio.
	return c->count >= c->max_clips && c->total_out_frames >= c->target_rate * 14u;
}

void fw_clip_collector_finish(fw_clip_collector *c, bb_fw_clip_set *out)
{
	if (!c || !out)
		return;
	commit_stage(c);
	memset(out, 0, sizeof(*out));
	for (unsigned i = 0; i < c->count; ++i) {
		fw_clip_normalize(c->clips[i].samples, c->clips[i].frames);
		fw_clip_apply_fade(c->clips[i].samples, c->clips[i].frames, c->clips[i].rate);
		out->clips[i] = c->clips[i];
		c->clips[i].samples = NULL;
	}
	out->count = c->count;
	c->count = 0;
	fw_clip_collector_free(c);
}

void fw_clip_collector_free(fw_clip_collector *c)
{
	if (!c || !c->dealloc)
		return;
	if (c->stage) {
		c->dealloc(c->stage);
		c->stage = NULL;
	}
	for (unsigned i = 0; i < BB_FW_CLIP_MAX_SLOTS; ++i) {
		if (c->clips[i].samples) {
			c->dealloc(c->clips[i].samples);
			c->clips[i].samples = NULL;
		}
	}
	c->count = 0;
}

void fw_clip_set_free(bb_fw_clip_set *set, bb_fw_dealloc_fn dealloc)
{
	if (!set || !dealloc)
		return;
	for (unsigned i = 0; i < BB_FW_CLIP_MAX_SLOTS; ++i) {
		if (set->clips[i].samples) {
			dealloc(set->clips[i].samples);
			set->clips[i].samples = NULL;
		}
	}
	set->count = 0;
}
