/* ARM Linux program (run under qemu-arm, ARM926 model): executes each vector's single instruction with the real ARM
 * semantics and writes the resulting registers, flags and data-area hash. No libc. After the tested instruction sits an
 * undefined instruction; the SIGILL handler reads the whole register state from the signal context and resumes the runner.
 * Build: arm-linux-gnueabihf-gcc -O1 -marm -march=armv5te -nostdlib -static -fno-pie -no-pie -ffreestanding
 *        diff_runner.c -o diff_runner
 * Use:   qemu-arm -cpu arm926 diff_runner VECTORS RESULTS
 * GPL-2.0-or-later. */
#include "diff_vec.h"

typedef uint32_t u32;
static inline long sys(long nr, long a, long b, long c, long d, long e, long f)
{
	register long r7 __asm__("r7") = nr, r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c,
	              r3 __asm__("r3") = d, r4 __asm__("r4") = e, r5 __asm__("r5") = f;
	__asm__ volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5) : "memory");
	return r0;
}
void *memcpy(void *d, const void *s, unsigned long n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int v, unsigned long n) { unsigned char *a = d; while (n--) *a++ = (unsigned char)v; return d; }

static dv_test tests_buf[1 << 16];     /* up to 65536 vectors per run */
static dv_result results_buf[1 << 16];
static dv_result out_state;
u32 saved_sp;
static u32 current, current_mode;

/* dv_run_arm / dv_run_thumb: load the registers and jump into the code page. dv_pop_return: where the handler resumes. */
__asm__(
	".text\n.arm\n"
	".macro RUN name, target\n"
	".global \\name\n"
	"\\name:\n"
	"	push {r4-r11, lr}\n"
	"	ldr r1, =saved_sp\n"
	"	str sp, [r1]\n"
	"	mov r12, r0\n"
	"	ldr r0, [r12, #60]\n"
	"	msr cpsr_f, r0\n"
	"	ldmia r12, {r0-r11}\n"
	"	ldr sp, [r12, #52]\n"
	"	ldr lr, [r12, #56]\n"
	"	ldr r12, [r12, #48]\n"
	"	ldr pc, [pc, #-4]\n"                 /* a load into the PC: bit 0 selects Thumb (ARMv5T); never a mov */
	"	.word \\target\n"
	".endm\n"
	"RUN dv_run_arm, 0x10000000\n"
	"RUN dv_run_thumb, 0x10000001\n"
	".global dv_pop_return\n"
	"dv_pop_return:\n"
	"	pop {r4-r11, pc}\n"
);
extern void dv_run_arm(dv_result *in);
extern void dv_run_thumb(dv_result *in);
extern void dv_pop_return(void);

static void print(const char *s) { unsigned n = 0; while (s[n]) n++; sys(4, 2, (long)s, n, 0, 0, 0); }
static void hex(u32 v)
{
	char b[9]; b[8] = 0;
	for (int i = 7; i >= 0; i--, v >>= 4) b[i] = "0123456789abcdef"[v & 15];
	print(b);
}

struct kernel_sigaction { void (*handler)(int, void *, void *); unsigned long flags; void (*restorer)(void); unsigned long mask[2]; };

static void on_signal(int sig, void *info, void *uc)
{
	(void)info;
	u32 *m = (u32 *)((char *)uc + 20);   /* ucontext.uc_mcontext: trap_no, error_code, oldmask, r0..r10, fp, ip, sp, lr, pc, cpsr */
	u32 expect = DV_CODE + (current_mode ? 2 : 4);
	if (sig != 4 || m[18] != expect) {
		print("diff_runner: unexpected signal "); hex((u32)sig); print(" at pc "); hex(m[18]); print(" in vector "); hex(current);
		print(" instruction "); hex(tests_buf[current].insn); print("\n");
		sys(248, 3, 0, 0, 0, 0, 0);
	}
	for (int i = 0; i < 13; i++) out_state.r[i] = m[3 + i];   /* r0..r10, r11 (fp), r12 (ip) */
	out_state.r[13] = m[16];
	out_state.r[14] = m[17];
	out_state.cpsr = m[19];
	m[16] = saved_sp;                    /* back to the runner: its stack, then pop {r4-r11, pc} in ARM state */
	m[18] = (u32)dv_pop_return;
	m[19] &= ~0x20u;
}

static long read_all(const char *path, void *buf, long cap)
{
	long fd = sys(5, (long)path, 0, 0, 0, 0, 0), total = 0, n;
	if (fd < 0) return -1;
	while ((n = sys(3, fd, (long)buf + total, cap - total, 0, 0, 0)) > 0) total += n;
	sys(6, fd, 0, 0, 0, 0, 0);
	return total;
}

int main_c(int argc, char **argv)
{
	if (argc < 3) return 2;
	long bytes = read_all(argv[1], tests_buf, sizeof(tests_buf));
	if (bytes < 0 || bytes % sizeof(dv_test)) return 2;
	unsigned count = (unsigned)(bytes / sizeof(dv_test));
	/* the code page and the data area at their fixed addresses */
	uint8_t *code = (uint8_t *)sys(192, DV_CODE, 0x1000, 7, 0x32, -1, 0);        /* mmap2 RWX, MAP_PRIVATE|ANON|FIXED */
	uint8_t *data = (uint8_t *)sys(192, DV_DATA, 0x1000, 3, 0x32, -1, 0);
	if ((u32)code != DV_CODE || (u32)data != DV_DATA) { print("diff_runner: mmap failed\n"); return 2; }
	static char altstack[16384];
	struct { void *sp; int flags; unsigned long size; } ss = {altstack, 0, sizeof(altstack)};
	sys(186, (long)&ss, 0, 0, 0, 0, 0);
	struct kernel_sigaction sa = {on_signal, 0x08000004 /* SA_ONSTACK | SA_SIGINFO */, 0, {0, 0}};
	sys(174, 4, (long)&sa, 0, 8, 0, 0);    /* SIGILL */
	sys(174, 7, (long)&sa, 0, 8, 0, 0);    /* SIGBUS */
	sys(174, 11, (long)&sa, 0, 8, 0, 0);   /* SIGSEGV */
	for (unsigned i = 0; i < count; i++) {
		const dv_test *t = &tests_buf[i];
		current = i;
		current_mode = t->mode;
		dv_fill_data(data, t->seed);
		uint32_t w[4];
		dv_layout(w, t);
		memset(code, 0, 64);
		memcpy(code, w, 16);
		dv_result in;
		memcpy(in.r, t->r, sizeof(in.r));
		in.cpsr = t->flags & DV_FLAG_MASK;
		sys(0xF0002, (long)code, (long)code + 0x40, 0, 0, 0, 0);   /* cacheflush: a no-op under qemu, right on a real core */
		if (t->mode == 0) dv_run_arm(&in); else dv_run_thumb(&in);
		results_buf[i] = out_state;
		results_buf[i].data_hash = dv_hash(data, DV_DATA_SIZE);
	}
	long fd = sys(5, (long)argv[2], 0x241 /* O_WRONLY|O_CREAT|O_TRUNC */, 0644, 0, 0, 0);
	if (fd < 0) return 2;
	long done = 0, want = (long)(count * sizeof(dv_result));
	while (done < want) { long n = sys(4, fd, (long)results_buf + done, want - done, 0, 0, 0); if (n <= 0) return 2; done += n; }
	sys(6, fd, 0, 0, 0, 0, 0);
	return 0;
}

/* _start: argc and argv from the initial stack, then exit_group with the result. */
__asm__(".text\n.arm\n.global _start\n_start:\n"
	"	ldr r0, [sp]\n	add r1, sp, #4\n"
	"	bic sp, sp, #7\n"
	"	bl main_c\n"
	"	mov r7, #248\n	svc 0\n");
