// systems/ps1/vram_rows.c against gpulib's own way of taking a transfer: a
// small model of GPUwriteDataMem that copies row by row. Random transfers in
// random pieces go through the model alone and through the block copy in
// front of it; VRAM, the transfer's position, what the model saw at the start
// and the end, and the words after the transfer must agree.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#define GPUwriteDataMem model_write
#include "../../systems/ps1/vram_rows.c"

struct psx_gpu gpu;
uint16_t *psx3d_vram2;
int pica_debug;
typedef struct {
	uint16_t vram[1024 * 512 + 64];   // with a guard behind it
	unsigned starts, finishes, commands, command_sum, words;
} machine;
static machine plain, blocks, *m;
static struct psx_gpu states[2];

static uint32_t rnd(void)
{
	static uint32_t s = 99;
	s ^= s << 13; s ^= s >> 17; s ^= s << 5;
	return s;
}
static int upto(int n) { return rnd() % n; }

static int take(uint32_t *data, int count)   // do_vram_io in gpu.c
{
	const uint16_t *in = (const uint16_t *)data;
	int left = count * 2;
	while (gpu.dma.h > 0 && left > 0) {
		if (!gpu.dma.offset)
			gpu.dma.y &= 511;
		int n = gpu.dma.w - gpu.dma.offset < left ? gpu.dma.w - gpu.dma.offset : left;
		for (int i = 0; i < n; i++) {
			uint16_t *p = &m->vram[(gpu.dma.y & 511) * 1024 + ((gpu.dma.x + gpu.dma.offset + i) & 1023)];
			if (!(gpu.ex_regs[6] & 2) || !(*p & 0x8000))
				*p = in[i] | (gpu.ex_regs[6] & 1) << 15;
		}
		in += n;
		left -= n;
		gpu.dma.offset += n;
		if (gpu.dma.offset == gpu.dma.w) {
			gpu.dma.offset = 0;
			gpu.dma.y++;
			gpu.dma.h--;
		}
	}
	if (!gpu.dma.h)
		m->finishes++;
	return count - left / 2;
}

void model_write(uint32_t *data, int count)
{
	m->words += count;
	if (gpu.cmd_len) {
		assert(gpu.cmd_len == 3);
		gpu.dma.x = gpu.cmd_buffer[1] & 1023;
		gpu.dma.y = gpu.cmd_buffer[1] >> 16 & 511;
		gpu.dma.w = ((gpu.cmd_buffer[2] - 1) & 1023) + 1;
		gpu.dma.h = (((gpu.cmd_buffer[2] >> 16) - 1) & 511) + 1;
		gpu.dma.offset = 0;
		gpu.dma.is_read = gpu.cmd_buffer[0] >> 29 == 6;
		gpu.dma_start = gpu.dma;
		gpu.cmd_len = 0;
		m->starts++;
	}
	while (count) {
		if (gpu.dma.h && !gpu.dma.is_read) {
			int n = take(data, count);
			data += n;
			count -= n;
			continue;
		}
		m->commands++;   // words that are not picture data
		m->command_sum = m->command_sum * 31 + *data++;
		count--;
	}
}

int main(void)
{
	static uint32_t data[1024 * 512 / 2 + 64];
	unsigned saved = 0;
	for (int round = 0; round < 20000; round++) {
		int w = upto(3) ? 2 * (1 + upto(40)) : 1 + upto(300), h = 1 + upto(upto(2) ? 12 : 260);
		int x = upto(4) ? upto(500) * 2 : upto(1024), y = upto(512);
		int words = (w * h + 1) / 2, extra = upto(5) ? 0 : 1 + upto(6);
		uint32_t mask = upto(12) ? 0 : upto(4);
		for (int i = 0; i < words + extra; i++)
			data[i] = rnd();
		uint32_t command = upto(30) ? 0xa0000000 : 0xc0000000, size = (w & 1023) | (uint32_t)(h & 511) << 16;
		int pieces[8], n = 0, rest = words + extra;
		while (n < 7 && rest > 1 && upto(3)) {
			pieces[n] = 1 + upto(rest - 1);
			rest -= pieces[n++];
		}
		pieces[n++] = rest;
		for (int side = 0; side < 2; side++) {
			m = side ? &blocks : &plain;
			gpu = states[side];
			gpu.vram = m->vram;
			gpu.ex_regs[6] = mask;
			gpu.dma.h = 0;
			gpu.cmd_buffer[0] = command;
			gpu.cmd_buffer[1] = x | (uint32_t)y << 16;
			gpu.cmd_buffer[2] = size;
			gpu.cmd_len = 3;
			uint32_t *at = data;
			for (int i = 0; i < n; i++) {
				(side ? __wrap_GPUwriteDataMem : model_write)(at, pieces[i]);
				at += pieces[i];
			}
			states[side] = gpu;
		}
		assert(!memcmp(&states[0].dma, &states[1].dma, sizeof(states[0].dma)));
		assert(plain.starts == blocks.starts && plain.finishes == blocks.finishes);
		assert(plain.commands == blocks.commands && plain.command_sum == blocks.command_sum);
		for (int i = 0; i < h && i < 512; i += h > 40 ? 7 : 1)
			assert(!memcmp(plain.vram + ((y + i) & 511) * 1024, blocks.vram + ((y + i) & 511) * 1024, 2048));
		if (round % 500 == 499)
			assert(!memcmp(plain.vram, blocks.vram, sizeof(plain.vram)));
	}
	saved = plain.words - blocks.words;
	assert(saved > plain.words / 4);
	printf("vram rows: 20000 transfers agree, %u of %u words went in blocks\n", saved, plain.words);
	return 0;
}
