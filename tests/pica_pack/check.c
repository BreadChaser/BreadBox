#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../core/plugins/gpu_pica/pica_pack_verts.h"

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

static void check_case(const uint32_t *w, uint32_t flags,
	uint32_t ox16_oy16, uint32_t du_dv, uint32_t colbits)
{
	uint32_t got[20], exp[20];
	memset(got, 0xa5, sizeof(got));
	memset(exp, 0xa5, sizeof(exp));
	ps1_pica_pack_verts(w, got + 1, flags, ox16_oy16, du_dv, colbits);
	ref_pack(w, exp + 1, flags, ox16_oy16, du_dv, colbits);
	assert(memcmp(got, exp, sizeof(got)) == 0);
}

int main(void)
{
	static const int16_t coords[] = { -1024, -513, -1, 0, 1, 511, 512, 1023 };
	static const int16_t offsets[] = { -1024, -320, 0, 512, 1023 };
	unsigned cases = 0;

	for (uint32_t flags = 0; flags < 32; ++flags) {
		int textured = (flags & PICA_PACK_TEXTURED) != 0;
		int gouraud_pkt = (flags & PICA_PACK_GOURAUD_PKT) != 0;
		int stride = 1 + textured + gouraud_pkt;
		for (size_t oi = 0; oi < sizeof(offsets) / sizeof(offsets[0]); ++oi) {
			int32_t ox = offsets[oi];
			int32_t oy = offsets[(oi + 2) % (sizeof(offsets) / sizeof(offsets[0]))];
			uint32_t ox16_oy16 = (uint32_t)(uint16_t)(ox * 16 + 8)
				| ((uint32_t)(uint16_t)(oy * 16 + 7) << 16);
			uint32_t du_dv = textured
				? ((uint32_t)(uint16_t)(-32 + (int)oi * 64) | ((uint32_t)(uint16_t)(1024 - (int)oi * 128) << 16))
				: 0x01230456u;
			uint32_t colbits = (flags & PICA_PACK_GOURAUD_COL) ? 0x80000000u : 0xff123456u;
			for (size_t ci = 0; ci < sizeof(coords) / sizeof(coords[0]); ++ci) {
				uint32_t pkt[16] = {0};
				for (int k = 0; k < 4; ++k) {
					int16_t vx = coords[(ci + (size_t)k) % 8];
					int16_t vy = coords[(ci + (size_t)k * 3) % 8];
					uint32_t *vk = pkt + k * stride;
					vk[0] = (0x20u + (uint32_t)k * 0x11u) << 24 | (0x102030u + (uint32_t)k * 0x050709u);
					/* Place high garbage bits above bit 10 to verify exact 11-bit sign extension. */
					vk[1] = ((uint32_t)(vx & 0x7ff) | (0xa800u * (uint32_t)(k & 1)))
						| (((uint32_t)(vy & 0x7ff) | (0x5800u * (uint32_t)((k + 1) & 1))) << 16);
					if (textured)
						vk[2] = 0xdead0000u | ((uint32_t)((k * 63 + ci * 19) & 0xffu))
							| ((uint32_t)((k * 97 + ci * 13) & 0xffu) << 8);
				}
				check_case(pkt, flags, ox16_oy16, du_dv, colbits);
				++cases;
			}
		}
	}
	printf("PICA pack: %u exact vertex packer comparisons\n", cases);
	return 0;
}
