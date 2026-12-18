// Runs c3d_abi_mismatch() from include/breadbox/c3d_abi.h on the real C3D_Context layout (the
// static assertions in that header are checked while compiling this file) with a valid
// context and with each field it checks corrupted. Built for ARM Linux; see run.sh.
#include <stdio.h>
#include <string.h>
#include "c3d_abi.h"
#include "../../systems/ps1/picadirect_words.h"
#include "../../systems/ps1/picadirect_uniforms.h"
#include "../../systems/ps1/picadirect_texenv.h"
#include "renderqueue_usage.h"

_Alignas(4) bool C3D_FVUnifDirty[2][C3D_FVUNIF_COUNT];
_Alignas(4) bool C3D_IVUnifDirty[2][C3D_IVUNIF_COUNT];
bool C3D_BoolUnifsDirty[2];

static C3D_Context good(void *buf, void *queue)
{
	C3D_Context c;
	memset(&c, 0, sizeof c);
	c.flags = 0xff804211;          /* what C3D_Init 1.7.1-2 stores before C3Di_RenderQueueInit */
	c.cmdBuf = buf;
	c.cmdBufSize = 0x100000 / 4;
	c.gxQueue.entries = queue;
	c.gxQueue.maxEntries = 32;
	return c;
}

static int register_words(void)
{
	static const u32 values[] = {0xabcdef01, 0, 0x12345678, 0xffffffff, 0x80000000};
	for (int n = 0; n <= 5; ++n)
		for (u32 first = 0; first < 1024 && first + n <= 1024; ++first) {
			u32 output[12] = {0};
			u32 expected[12] = {0};
			output[0] = expected[0] = 0xfeedbeef;
			output[11] = expected[11] = 0xdeadbeef;
			for (int i = 0; i < n; ++i) {
				expected[2 * i + 1] = values[i];
				expected[2 * i + 2] = GPUCMD_HEADER(0, 0xF, first + i);
			}
			if (put_words(output + 1, first, values, n) != output + 1 + 2 * n ||
			    memcmp(output, expected, sizeof(output))) {
				fprintf(stderr, "direct register writes differ at %u (%d words)\n", first, n);
				return 1;
			}
		}
	puts("direct register writes match complete packets");
	return 0;
}

static int dirty_flags(bool *flags, unsigned count)
{
	for (unsigned index = 0; index < count; ++index) {
		flags[index] = true;
		bool skipped = uniforms_clean();
		flags[index] = false;
		if (skipped || !uniforms_clean()) {
			fprintf(stderr, "wrong uniform scan result at flag %u of %u\n", index, count);
			return 1;
		}
	}
	return 0;
}

static int uniforms(void)
{
	for (unsigned stage = 0; stage < 2; ++stage) {
		if (dirty_flags(C3D_FVUnifDirty[stage], C3D_FVUNIF_COUNT) ||
		    dirty_flags(C3D_IVUnifDirty[stage], C3D_IVUNIF_COUNT) ||
		    dirty_flags(&C3D_BoolUnifsDirty[stage], 1))
			return 1;
	}
	puts("clean draw and all individual shader flags match the SDK fallback");
	return 0;
}

static int command_bank_usage(void)
{
	for (unsigned half = 0; half < 2; ++half) {
		unsigned words = (1u << 18) >> half;
		volatile float divisor = words;
		for (unsigned left = 0; left <= words; ++left) {
			float expected = 1.0f - (float)left / divisor;
			float actual = renderqueue_usage(left, half);
			if (memcmp(&expected, &actual, sizeof(expected))) {
				fprintf(stderr, "%u-word bank usage differs at %u remaining words\n", words, left);
				return 1;
			}
		}
	}
	puts("command bank usage matches every valid remaining word count");
	return 0;
}

void picadirect_copy_tail(u32 *out, const u32 *words, unsigned bytes);

static int draw_template_copy(void)
{
	u32 input[21], output[23], expected[23];
	for (unsigned i = 0; i < 21; ++i)
		input[i] = 0x12345678u ^ (i * 1787u);
	for (unsigned words = 0; words <= 21; ++words) {
		memset(output, 0x9a, sizeof(output));
		memset(expected, 0x9a, sizeof(expected));
		memcpy(expected + 1, input, words * sizeof(*input));
		picadirect_copy_tail(output + 1, input, words * sizeof(*input));
		if (memcmp(output, expected, sizeof(output))) {
			fprintf(stderr, "draw template copy differs for %u words\n", words);
			return 1;
		}
	}
	puts("aligned draw template copies preserve the packet and its guards");
	return 0;
}

static int texture_environment_stages(void)
{
	for (unsigned mask = 0; mask < 64; ++mask) {
		u32 flags = ~((u32)C3DiF_TexEnvAll) | (mask << 26);
		u32 dirty = texenv_dirty(flags);
		for (unsigned stage = 0; stage < 6; ++stage) {
			if ((flags & C3DiF_TexEnv(stage)) && (!dirty || texenv_next(&dirty) != stage)) {
				fprintf(stderr, "texture environment stage order differs for mask %u\n", mask);
				return 1;
			}
		}
		if (dirty)
			return 1;
	}
	puts("all 64 texture environment masks preserve stage order");
	return 0;
}

int main(void)
{
	static u32 buf[16] __attribute__((aligned(16)));
	static gxCmdEntry_s queue[32];
	int bad = 0;
	C3D_Context c = good(buf, queue);
	const char *r = c3d_abi_mismatch(&c, 0x100000);
	printf("valid context      -> %s\n", r ? r : "ok");
	bad += r != NULL;
	c = good(buf, queue); c.flags = 0;                  r = c3d_abi_mismatch(&c, 0x100000); printf("inactive           -> %s\n", r); bad += !r;
	c = good(buf, queue); c.cmdBuf = NULL;              r = c3d_abi_mismatch(&c, 0x100000); printf("no command buffer  -> %s\n", r); bad += !r;
	c = good(buf, queue); c.cmdBuf = (u32 *)((char *)buf + 4); r = c3d_abi_mismatch(&c, 0x100000); printf("misaligned buffer  -> %s\n", r); bad += !r;
	c = good(buf, queue); c.cmdBufSize = 0x100000;      r = c3d_abi_mismatch(&c, 0x100000); printf("size in bytes      -> %s\n", r); bad += !r;
	c = good(buf, queue); c.gxQueue.entries = NULL;     r = c3d_abi_mismatch(&c, 0x100000); printf("no queue entries   -> %s\n", r); bad += !r;
	c = good(buf, queue); c.gxQueue.maxEntries = 64;    r = c3d_abi_mismatch(&c, 0x100000); printf("64-entry queue     -> %s\n", r); bad += !r;
	printf("sizeof(C3D_Context) = %zu (static asserts passed at compile time)\n", sizeof c);
	return bad + register_words() + uniforms() + command_bank_usage() + draw_template_copy()
		+ texture_environment_stages();
}
