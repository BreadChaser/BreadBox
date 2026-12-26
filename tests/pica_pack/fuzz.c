#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../../core/plugins/gpu_pica/pica_pack_verts.h"
#include "../../core/plugins/gpu_pica/packet_bounds.h"

static uint32_t rng_state = 0x51a7c3d9u;
static uint32_t next_u32(void)
{
	uint32_t x = rng_state;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	rng_state = x;
	return x;
}

static int32_t ref_sext11(uint32_t v)
{
	v &= 0x7ffu;
	return (v & 0x400u) ? (int32_t)(v | ~0x7ffu) : (int32_t)v;
}

static void ref_pack(const uint32_t *w, uint32_t *ow, uint32_t flags,
	uint32_t ox16_oy16, uint32_t du_dv, uint32_t colbits)
{
	int quad = (flags & PICA_PACK_QUAD) != 0;
	int textured = (flags & PICA_PACK_TEXTURED) != 0;
	int gouraud_pkt = (flags & PICA_PACK_GOURAUD_PKT) != 0;
	int need_clamp = (flags & PICA_PACK_NEED_CLAMP) != 0;
	int gouraud_col = (flags & PICA_PACK_GOURAUD_COL) != 0;
	int stride = 1 + textured + gouraud_pkt;
	int n = quad ? 4 : 3;
	int32_t ox16 = (int16_t)(ox16_oy16 & 0xffffu);
	int32_t oy16 = (int16_t)(ox16_oy16 >> 16);
	int32_t du = (int16_t)(du_dv & 0xffffu);
	int32_t dv = (int16_t)(du_dv >> 16);
	uint32_t q[4][3];

	for (int k = 0; k < n; ++k) {
		const uint32_t *vk = w + k * stride;
		uint32_t xy = vk[1];
		int32_t gx = ox16 + ref_sext11(xy) * 16;
		int32_t gy = oy16 + ref_sext11(xy >> 16) * 16;
		if (need_clamp) {
			if (gx >= 16383)
				gx = 16383;
			if (gy >= 8191)
				gy = 8191;
		}
		q[k][0] = (uint32_t)(uint16_t)gx | ((uint32_t)(uint16_t)gy << 16);
		if (textured) {
			uint32_t uv = vk[2];
			int32_t u = (int32_t)(uv & 0xffu) + du;
			int32_t v = (int32_t)((uv >> 8) & 0xffu) + dv;
			q[k][1] = (uint32_t)(uint16_t)u | ((uint32_t)(uint16_t)v << 16);
		} else {
			q[k][1] = du_dv;
		}
		q[k][2] = gouraud_col ? ((vk[0] & 0x00ffffffu) | colbits) : colbits;
	}
	static const int order[6] = { 0, 1, 2, 1, 3, 2 };
	int out_verts = quad ? 6 : 3;
	for (int k = 0; k < out_verts; ++k) {
		ow[k * 3 + 0] = q[order[k]][0];
		ow[k * 3 + 1] = q[order[k]][1];
		ow[k * 3 + 2] = q[order[k]][2];
	}
}

static uint8_t *alloc_guarded(size_t page)
{
	uint8_t *p = mmap(NULL, 3 * page, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(p != MAP_FAILED);
	assert(mprotect(p, page, PROT_NONE) == 0);
	assert(mprotect(p + 2 * page, page, PROT_NONE) == 0);
	return p + page;
}

int main(void)
{
	for (int i = 0; i < 100000; i++) {
		int n = 3 + (i & 1), tex = (i >> 1) & 1, step = 1 + tex + ((i >> 2) & 1);
		uint32_t packet[12];
		int min[4] = {1024,1024,255,255}, max[4] = {-1024,-1024,0,0};
		for (int j = 0; j < n; j++) {
			uint32_t xy = packet[j*step] = next_u32(), uv = next_u32();
			if (tex) packet[j*step+1] = uv;
			int val[] = {ref_sext11(xy), ref_sext11(xy >> 16), uv & 255, (uv >> 8) & 255};
			for (int k = 0; k < 4; k++) {
				if (val[k] < min[k]) min[k] = val[k];
				if (val[k] > max[k]) max[k] = val[k];
			}
		}
		packet_box box = packet_bounds(packet,n,step,tex);
		assert(((int16_t)box.lo >> 5) == min[0] && ((int32_t)box.lo >> 21) == min[1]);
		assert(((int16_t)box.hi >> 5) == max[0] && ((int32_t)box.hi >> 21) == max[1]);
		assert(!tex || ((box.uvlo & 65535) == (unsigned)(min[2]+256*min[3]) &&
			(box.uvhi & 65535) == (unsigned)(max[2]+256*max[3])));
	}

	size_t page = (size_t)sysconf(_SC_PAGESIZE);
	uint8_t *in_page = alloc_guarded(page);
	uint8_t *out_page = alloc_guarded(page);

	for (unsigned i = 0; i < 50000; ++i) {
		uint32_t flags = next_u32() & 31u;
		int quad = (flags & PICA_PACK_QUAD) != 0;
		int textured = (flags & PICA_PACK_TEXTURED) != 0;
		int gouraud_pkt = (flags & PICA_PACK_GOURAUD_PKT) != 0;
		int stride = 1 + textured + gouraud_pkt;
		int n = quad ? 4 : 3;
		/* Exact packet length in words: last vertex needs [0] (if gouraud_col), [1] (xy), [2] (if textured). */
		size_t pkt_words = (size_t)(n - 1) * (size_t)stride + (size_t)(textured ? 3 : 2);
		size_t out_words = (size_t)(quad ? 6 : 3) * 3;
		/* Alternate placing input/output right against the trailing or leading guard page. */
		uint32_t *w = (i & 1u)
			? (uint32_t *)(in_page + page - pkt_words * sizeof(uint32_t))
			: (uint32_t *)in_page;
		uint32_t *ow = (i & 2u)
			? (uint32_t *)(out_page + page - out_words * sizeof(uint32_t))
			: (uint32_t *)out_page;
		for (size_t k = 0; k < pkt_words; ++k)
			w[k] = next_u32();
		uint32_t ox16_oy16 = next_u32();
		uint32_t du_dv = next_u32();
		uint32_t colbits = (flags & PICA_PACK_GOURAUD_COL)
			? (next_u32() & 0xff000000u)
			: next_u32();
		uint32_t ref[18];
		ps1_pica_pack_verts(w, ow, flags, ox16_oy16, du_dv, colbits);
		ref_pack(w, ref, flags, ox16_oy16, du_dv, colbits);
		assert(memcmp(ow, ref, out_words * sizeof(uint32_t)) == 0);
	}
	puts("PICA pack fuzz: 50000 guarded packets, 0 mismatches");
	return 0;
}
