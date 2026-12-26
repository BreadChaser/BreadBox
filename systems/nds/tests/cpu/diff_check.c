/* Host side of the differential test: runs every vector's instruction on the interpreter (ARMv5TE) and compares
 * registers, N Z C V Q and the data area with the results qemu-arm produced for the same vectors.
 *   diff_check VECTORS RESULTS
 * GPL-2.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arm_cpu.h"
#include "diff_vec.h"
#include "testbus.h"

static void *slurp(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	fseek(f, 0, SEEK_SET);
	void *p = malloc(*size ? *size : 1);
	if (!p || fread(p, 1, *size, f) != *size) { free(p); fclose(f); return NULL; }
	fclose(f);
	return p;
}

int main(int argc, char **argv)
{
	if (argc < 3) return 2;
	size_t vb, rb;
	dv_test *tests = slurp(argv[1], &vb);
	dv_result *ref = slurp(argv[2], &rb);
	if (!tests || !ref || vb % sizeof(dv_test) || rb != vb / sizeof(dv_test) * sizeof(dv_result)) { fprintf(stderr, "bad input files\n"); return 2; }
	size_t count = vb / sizeof(dv_test), bad = 0;
	test_bus bus = {0};
	tb_add(&bus, DV_CODE, 0x1000);
	tb_add(&bus, DV_DATA, DV_DATA_SIZE);
	bb_arm_bus b = tb_bus(&bus);
	for (size_t i = 0; i < count; i++) {
		const dv_test *t = &tests[i];
		uint32_t w[4];
		dv_layout(w, t);
		memset(bus.reg[0].data, 0, 0x1000);
		memcpy(bus.reg[0].data, w, 16);
		dv_fill_data(bus.reg[1].data, t->seed);
		bb_arm cpu;
		bb_arm_init(&cpu, BB_ARM_V5TE, &b);
		bb_arm_set_cpsr(&cpu, BB_MODE_USR | (t->flags & DV_FLAG_MASK) | (t->mode ? BB_PSR_T : 0));
		memcpy(cpu.r, t->r, sizeof(t->r));
		cpu.r[15] = DV_CODE;
		bb_arm_step(&cpu);
		uint32_t expect_pc = DV_CODE + (t->mode ? 2 : 4);
		dv_result got = {0};
		memcpy(got.r, cpu.r, sizeof(got.r));
		got.cpsr = cpu.cpsr & DV_FLAG_MASK;
		got.data_hash = dv_hash(bus.reg[1].data, DV_DATA_SIZE);
		bool same = got.data_hash == ref[i].data_hash && got.cpsr == (ref[i].cpsr & DV_FLAG_MASK) && cpu.r[15] == expect_pc &&
		            !memcmp(got.r, ref[i].r, sizeof(got.r));
		if (!same) {
			if (bad < 25) {
				printf("MISMATCH vector %zu %s insn %08x flags %08x\n", i, t->mode ? "thumb" : "arm", t->insn, t->flags);
				for (int k = 0; k < 15; k++)
					if (got.r[k] != ref[i].r[k]) printf("  r%d: interpreter %08x qemu %08x (in %08x)\n", k, got.r[k], ref[i].r[k], t->r[k]);
				if (got.cpsr != (ref[i].cpsr & DV_FLAG_MASK)) printf("  flags: interpreter %08x qemu %08x\n", got.cpsr, ref[i].cpsr & DV_FLAG_MASK);
				if (got.data_hash != ref[i].data_hash) printf("  data area differs\n");
				if (cpu.r[15] != expect_pc) printf("  pc %08x, expected %08x\n", cpu.r[15], expect_pc);
			}
			bad++;
		}
	}
	tb_free(&bus);
	free(tests);
	free(ref);
	printf("differential: %zu vectors, %zu mismatches\n", count, bad);
	return bad ? 1 : 0;
}
