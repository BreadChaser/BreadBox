/* GPL-2.0-or-later. Which GBA BIOS a postcard or Continue point was made with.
 *
 * The app runs gba_bios.bin from the BIOS folder when it is there, else its built-in replacement.
 * A state holds the CPU registers but not the BIOS code, and most games wait for VBlank inside the BIOS (or keep
 * pointers into it: the sound driver's jump list): a state made under one BIOS and run on the other freezes.
 *
 * Saving stamps the BIOS identity (built-in, or the file's CRC-32) into the end of the state's padding field, which the
 * core never reads. Loading compares it with the BIOS this session runs:
 *  - same BIOS: load.
 *  - made with the built-in BIOS: load, then switch the session to the built-in BIOS (always available).
 *  - made with a BIOS file: if that file (same CRC-32) is on the SD card, load and switch the session to it.
 *  - made with the retail BIOS (its well-known CRC-32) that is not here: translate it to the built-in BIOS (below).
 *  - otherwise refuse before touching anything, saying why and what to do (the shell keeps the files as they are).
 * Switching works both ways any number of times (Undo after loading a built-in postcard goes back to the file).
 * States made before stamps (0.9.4 and older) use the 0.9.5 Automatic restore rules with the image
 * Automatic would have used at launch. The launch choice and any earlier restore are irrelevant to those rules.
 *
 * Translation (retail -> built-in): what a retail state holds of its BIOS is where the CPU waits or returns inside it.
 * A wait (IntrWait/VBlankIntrWait/Halt) is backed out: the registers and stacks are put back as they were at the game's
 * SWI instruction, so the game calls it again, under the built-in BIOS. The IRQ return address is translated only
 * when it is still in the IRQ link register with a standard BIOS frame. A PC inside the IRQ stub moves to its
 * counterpart in the built-in stub. IRQs whose handler saved the link register elsewhere or interrupted BIOS code
 * are refused, as are other in-progress BIOS calls. This does not detect BIOS entry points a game previously copied
 * into RAM, such as SoundGetJumpList results. The corrections go to the loaded core (gba_state_bios_switch), so the
 * file on the SD card keeps its BIOS tag until the game saves a new state. */
#include <stdbool.h>
#include <errno.h>
#include <dirent.h>
#include "gba_paths.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "gba_state_bios.h"
#include "bb_bios.h"
#include "cold_code.h"
#ifdef __3DS__
#include "app_log.h"
#else
#define log_printf(...) ((void)0)
#endif
BB_MENU_OBJECT;   /* runs only when a postcard or Continue point is saved or loaded */
BB_MENU_TEXT_STRINGS;   /* its string literals go to the code gaps: constant room is the scarce kind */
#ifndef GBA_CORE
#define GBA_CORE(name) gpsp_##name
#endif
#define GBA_WRAP_BIOS __wrap_gpsp_load_bios
#ifndef __3DS__
#undef GBA_WRAP_BIOS
#define GBA_WRAP_BIOS __wrap_load_bios
#endif
extern unsigned char GBA_CORE(bios_rom)[GBA_BIOS_SIZE], GBA_CORE(open_gba_bios_rom)[GBA_BIOS_SIZE];
extern int GBA_CORE(dynarec_enable);
extern bool GBA_CORE(gamepak_header_nonstandard), GBA_CORE(require_m1_hle_bios);
void GBA_CORE(flush_dynarec_caches)(void);
extern unsigned char *GBA_CORE(rom_translation_ptr), *GBA_CORE(last_rom_translation_ptr), *GBA_CORE(rom_translation_cache);
extern unsigned char *GBA_CORE(bios_swi_entrypoint);
extern uint32_t GBA_CORE(rom_cache_watermark);
extern uint32_t GBA_CORE(reg)[64], GBA_CORE(reg_mode)[7][7];
unsigned char *GBA_CORE(block_lookup_address_arm)(uint32_t pc);

/* Retain the recorded order of the restore messages and stamp magic in read-only data. */
static const char text_missing[] __attribute__((no_reorder)) =
	"This save point was made with the GBA BIOS file. Put " BBP_GBA_BIOS_NAME " back in " BBP_BIOS_PATH "/ to load it.";
static const char text_continue[] __attribute__((no_reorder)) =
	"Your Continue point was made with a GBA BIOS file that is not on the SD card now. "
	"Put that " BBP_GBA_BIOS_NAME " back in " BBP_BIOS_PATH "/ to continue. Your Continue point and saves are kept.";
static const char text_brief[] __attribute__((no_reorder)) = "Needs the GBA BIOS file it was made with.";
static const char text_other[] __attribute__((no_reorder)) =
	"This save point was made with a different GBA BIOS file. Put that " BBP_GBA_BIOS_NAME " in " BBP_BIOS_PATH "/ to load it.";
static const char magic[10] __attribute__((no_reorder)) = {'B', 'B', 'G', 'B', 'A', 'B', 'I', 'O', 'S', '1'};
static const char text_memory[] BB_MENU_CONST = "Not enough memory";
enum { STAMP = 16, KIND_BUILTIN = 1, KIND_FILE = 2 };

/* CRC-32 (IEEE), bit by bit: no table and no library; 16 KiB in a few milliseconds, once per postcard. */
static uint32_t crc32_of(const unsigned char *p, size_t n)
{
	uint32_t c = 0xFFFFFFFFu;
	while (n--) {
		c ^= *p++;
		for (unsigned k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1)));
	}
	return ~c;
}

/* The current BIOS: built-in (crc 0) or a file with its CRC-32; worked out once per game and per switch, so stamping
 * a rewind frame or checking a state costs no CRC. */
static unsigned id_kind;
static uint32_t id_crc;
static bool id_known;
static uint32_t requested;
static char requested_file[64];   /* the choice's file when it is not gba_bios.bin in the BIOS folder: "gba/custom.bin" */
static bool launch_failed;
static unsigned char *automatic_copy BB_LATE_BSS;
static bool automatic_resident BB_LATE_BSS, automatic_unavailable BB_LATE_BSS;
BB_MENU_CODE void gba_state_bios_request(uint32_t choice) {requested = choice;}
BB_MENU_CODE void gba_state_bios_request_file(const char *file)
{
	snprintf(requested_file, sizeof(requested_file), "%s", file ? file : "");
}
BB_MENU_CODE bool gba_state_bios_launch_failed(void) {return launch_failed;}
static unsigned current(uint32_t *crc)
{
	if (!id_known) {
		id_kind = memcmp(GBA_CORE(bios_rom), GBA_CORE(open_gba_bios_rom), GBA_BIOS_SIZE) ? KIND_FILE : KIND_BUILTIN;
		id_crc = id_kind == KIND_FILE ? crc32_of(GBA_CORE(bios_rom), GBA_BIOS_SIZE) : 0;
		id_known = true;
	}
	*crc = id_crc;
	return id_kind;
}

BB_MENU_CODE uint32_t gba_state_bios_file_crc(void)
{
	uint32_t crc;
	current(&crc);
	return crc;
}
/* The retail GBA BIOS, known by its well-known CRC-32 (never by size or name); any other file is unknown here. The host
 * test builds with its stand-in's (a BIOS written with the retail layout: the retail file is not redistributable). */
static uint32_t le32(const unsigned char *p) {return p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;}

/* A BSON element's value size (the core's state document uses these types only). */
static size_t value_size(unsigned char type, const unsigned char *v, const unsigned char *end)
{
	switch (type) {
	case 0x01: case 0x12: return 8;
	case 0x08: return 1;
	case 0x10: return 4;
	case 0x02: return end - v >= 4 && le32(v) <= (size_t)(end - v) - 4 ? 4 + (size_t)le32(v) : SIZE_MAX;
	case 0x03: case 0x04: return end - v >= 4 ? (size_t)le32(v) : SIZE_MAX;
	case 0x05: return end - v >= 5 && le32(v) <= (size_t)(end - v) - 5 ? 5 + (size_t)le32(v) : SIZE_MAX;
	default: return SIZE_MAX;
	}
}

/* The value of key in the document at doc (type checked), or NULL. */
static const unsigned char *find(const unsigned char *doc, const unsigned char *limit, const char *key,
                                 unsigned char want, size_t *size)
{
	if (limit - doc < 5 || le32(doc) < 5 || le32(doc) > (size_t)(limit - doc))
		return NULL;
	const unsigned char *p = doc + 4, *end = doc + le32(doc) - 1;
	while (p < end) {
		unsigned char type = *p++;
		const unsigned char *name = p;
		while (p < end && *p) p++;
		if (p >= end) return NULL;
		const unsigned char *v = ++p;
		size_t n = value_size(type, v, end);
		if (n == SIZE_MAX || n > (size_t)(end - v)) return NULL;
		if (type == want && !strcmp((const char *)name, key)) {
			if (size) *size = n;
			return v;
		}
		p = v + n;
	}
	return NULL;
}

/* Where the stamp goes: the last STAMP bytes of the padding field's data, or NULL if the state has none. */
static unsigned char *stamp_at(const void *state, size_t len)
{
	const unsigned char *s = state;
	size_t n;
	const unsigned char *pad = find(s, s + len, "zpadding", 0x05, &n);
	if (!pad || n < 5 + STAMP)
		return NULL;
	return (unsigned char *)pad + n - STAMP;
}

/* What the core's state leaves out (gba-core/savestate.c): its data goes into the start of the padding field, found by
 * the same bounds-checked lookup as the stamp above. save: after a state was made; otherwise after one was loaded. */
void GBA_CORE(gba_core_extra)(unsigned char *pad, unsigned n, unsigned save);
static __attribute__((noinline)) void gba_state_extra(void *state, size_t len, bool save)
{
	size_t n;
	const unsigned char *pad = find(state, (const unsigned char *)state + len, "zpadding", 0x05, &n);
	if (pad && n > 5)
		GBA_CORE(gba_core_extra)((unsigned char *)pad + 5, (unsigned)(n - 5), save);
}

/* Keep the entry point in its legacy menu slot. */
static __attribute__((noinline)) void stamp_body(void *state, size_t len)
{
	unsigned char *p = stamp_at(state, len);
	if (!p)
		return;
	uint32_t crc;
	unsigned kind = current(&crc);
	memcpy(p, magic, sizeof(magic));
	p[10] = (unsigned char)kind;
	p[11] = 0;
	for (unsigned i = 0; i < 4; i++) p[12 + i] = (unsigned char)(crc >> (8 * i));
}
void gba_state_bios_stamp(void *state, size_t len)
{
	gba_state_extra(state, len, true);   /* what the core's state leaves out (the unread sound, the EEPROM flag) */
	stamp_body(state, len);
}

const char *gba_state_bios_continue_text(void) {return text_continue;}
const char *gba_state_bios_brief(void) {return text_brief;}
BB_MENU_CODE bool gba_state_bios_memory_refusal(const char *reason)
{return reason == text_memory;}

static const char *folder = BBP_BIOS_DIR;
void gba_state_bios_folder(const char *dir) {folder = dir;}

/* The file a start reads: the choice's own, else gba_bios.bin in the BIOS folder (the core's path), else the same name
 * in its gba/ folder. */
static BB_MENU_CODE FILE *open_bios(const char *path, uint32_t want)
{
	char own[256];
	int n;
	if (requested_file[0] && want == requested) {
		n = snprintf(own, sizeof(own), "%s/%s", folder, requested_file);
		return n >= 0 && n < (int)sizeof(own) ? fopen(own, "rb") : NULL;
	}
	FILE *f = fopen(path, "rb");
	if (!f && errno == ENOENT) {
		n = snprintf(own, sizeof(own), "%s/" BB_BIOS_GBA_DIR BBP_GBA_BIOS_NAME, folder);
		if (n >= 0 && n < (int)sizeof(own)) f = fopen(own, "rb");
		if (!f && errno == ENOTDIR) errno = ENOENT;   /* a file where gba/ would be is no folder, so no BIOS */
	}
	return f;
}

/* Read and validate the same open file. A prefix of a longer file is never usable. */
static BB_MENU_CODE bool read_open(FILE *f, unsigned char *buf, uint32_t want)
{
	if (!f) return false;
	bool ok = fread(buf, 1, GBA_BIOS_SIZE, f) == GBA_BIOS_SIZE &&
	          fgetc(f) == EOF && !ferror(f) && gba_bios_header(buf);
	if (fclose(f)) ok = false;
	return ok && crc32_of(buf, GBA_BIOS_SIZE) == want;
}

static BB_MENU_CODE int launch_bios(char *path)
{
	uint32_t want = requested;
	unsigned char *resident = GBA_CORE(bios_rom);
	const bool custom = requested_file[0] && want == requested;   /* not Automatic's file */
	FILE *f = open_bios(path, want);
	if (!f) {
		launch_failed = want > BB_BIOS_BUILTIN || (want == BB_BIOS_AUTOMATIC && errno != ENOENT);
		return -1;
	}
	/* Released Automatic reads a prefix into the existing image and looks
	 * only at byte zero. Use exact length and CRC for an explicit choice. */
	size_t bytes = fread(resident, 1, GBA_BIOS_SIZE, f);
	bool exact = want > BB_BIOS_BUILTIN && bytes == GBA_BIOS_SIZE && fgetc(f) == EOF && !ferror(f);
	if (fclose(f)) exact = false;
	bool accepted = gba_bios_header(resident);
	bool install = accepted && (!want || (exact && crc32_of(resident, GBA_BIOS_SIZE) == want));
	if (accepted && !install && !custom) {
		automatic_copy = malloc(GBA_BIOS_SIZE);
		if (automatic_copy) memcpy(automatic_copy, resident, GBA_BIOS_SIZE);
		else automatic_unavailable = true;
	}
	automatic_resident = install && !custom;
	launch_failed = !install && want != BB_BIOS_BUILTIN;
	return install ? 0 : -1;
}

/* At core load only. The core takes its built-in path before any guest code
 * if this entry returns failure. Reset and restore never enter it. */
BB_MENU_CODE int GBA_WRAP_BIOS(char *path)
{ return launch_bios(path); }

static bool forces_builtin(void)
{
	return GBA_CORE(gamepak_header_nonstandard) || GBA_CORE(require_m1_hle_bios);
}

/* The BIOS file on the SD card if it is a usable one with this CRC-32 (the core only uses a file whose first byte is
 * 0x18, and never for cartridges it forces onto the built-in BIOS). Returns a 16 KiB copy to free, or NULL. */
static bool bios_path(char path[256])
{
	int n = snprintf(path, 256, "%s/" BBP_GBA_BIOS_NAME, folder);
	return n >= 0 && n < 256;
}

/* A state made with a file of the gba/ folder (any name) is restored from it, whatever this session started with. */
static BB_MENU_CODE bool read_gba_folder(unsigned char *buf, uint32_t want)
{
	char path[256];
	int n = snprintf(path, sizeof(path), "%s/gba", folder);
	DIR *dir = n >= 0 && n < (int)sizeof(path) - 2 ? opendir(path) : NULL;
	if (!dir) return false;
	path[n++] = '/';
	bool found = false;
	for (unsigned seen = 0; !found && seen < 512; seen++) {
		const struct dirent *entry = readdir(dir);
		if (!entry) break;
		if (strlen(entry->d_name) >= sizeof(path) - (size_t)n) continue;
		strcpy(path + n, entry->d_name);
		found = read_open(fopen(path, "rb"), buf, want);
	}
	closedir(dir);
	return found;
}

static __attribute__((noinline)) unsigned char *file_bios(uint32_t want)
{
	if (forces_builtin())
		return NULL;
	char path[256];
	if (!bios_path(path))
		return NULL;
	unsigned char *buf = malloc(GBA_BIOS_SIZE);
	if (!buf) return NULL;
	if (read_open(open_bios(path, want), buf, want) || read_gba_folder(buf, want))
		return buf;
	free(buf);
	return NULL;
}

static const unsigned char *state_reg(const void *state, size_t len, const char *index)
{
	const unsigned char *s = state;
	const unsigned char *cpu = find(s, s + len, "cpu", 0x03, NULL);
	const unsigned char *regs = cpu ? find(cpu, s + len, "regs", 0x04, NULL) : NULL;
	return regs ? find(regs, s + len, index, 0x10, NULL) : NULL;
}

/* A state made before stamps, halted inside the BIOS (CPU_HALT_STATE, register 18, is 1): where it halted. */
static bool halted_in_bios(const void *state, size_t len, uint32_t *pc)
{
	const unsigned char *r15 = state_reg(state, len, "15"), *r18 = state_reg(state, len, "18");
	if (!r15 || !r18 || le32(r18) != 1 || le32(r15) >= GBA_BIOS_SIZE)
		return false;
	*pc = le32(r15);
	return true;
}
/* The built-in BIOS halts only after these four HALTCNT writes (CustomHalt, Halt, Stop, IntrWait). */
static bool builtin_halt(uint32_t pc) {return pc == 0x3d4 || pc == 0x3e4 || pc == 0x3f4 || pc == 0x4a0;}

/* The CPU as a state holds it (read from the state's bytes before a load, or from the loaded core after it) */
typedef struct {
	uint32_t r[19];           /* registers 0-15, 16 CPSR, 17 the core's mode, 18 halt */
	uint32_t bank[7][7];      /* the other modes' registers (5 = SP, 6 = LR) by the core's mode & 15 */
	const unsigned char *iwram;   /* the 32 KiB of internal work RAM, where the BIOS stacks are */
} cpu_view;
enum { MODE_SYSTEM = 0x10, BANK_USER = 0, BANK_IRQ = 1, BANK_SVC = 3, HALTED = 1 };

static bool in_iwram(uint32_t a) {return a >= 0x03000000 && a <= 0x03007FFC && !(a & 3);}
static uint32_t word(const cpu_view *v, uint32_t a) {return le32(v->iwram + (a & 0x7FFF));}
static unsigned bank_of(const cpu_view *v) {return v->r[17] & 15;}
static uint32_t sp_of(const cpu_view *v, unsigned b) {return bank_of(v) == b ? v->r[13] : v->bank[b][5];}
static uint32_t *lr_of(cpu_view *v, unsigned b) {return bank_of(v) == b ? &v->r[14] : &v->bank[b][6];}

/* The retail BIOS, where it matters: IRQ stub 0x128-0x13c returns to 0x138; the SWI dispatcher pushes {r11,r12,lr} and
 * SPSR on the supervisor stack, then {r2,lr} on the game's stack, and its calls return to 0x170; IntrWait/VBlankIntrWait
 * halt at 0x348 with {r4,lr} pushed, Halt/Stop at 0x1b4 with nothing pushed. Built-in: the stub runs 0x20-0x34 and
 * returns to 0x30. */
enum { R_IRQ_START = 0x128, R_IRQ_CALL = 0x134, R_IRQ_RET = 0x138, R_IRQ_EXIT = 0x13c,
       R_SWI_RET = 0x170, B_IRQ_START = 0x20, B_IRQ_RET = 0x30,
       IRQ_STACK_TOP = 0x03007FA0, IRQ_FRAME = IRQ_STACK_TOP - 6 * 4, SVC_STACK_TOP = 0x03007FE0 };

/* Back a halted retail BIOS wait out to the game's SWI instruction */
static bool back_out(cpu_view *v)
{
	uint32_t pc = v->r[15];
	bool intrwait = pc == 0x348;
	if ((!intrwait && pc != 0x1b4) || v->r[18] != HALTED || bank_of(v) != BANK_USER || (v->r[16] & 0x3F) != 0x1F)
		return false;
	uint32_t sp = v->r[13], frame = sp + (intrwait ? 8 : 0), svc = v->bank[BANK_SVC][5];
	if (!in_iwram(sp) || !in_iwram(frame + 4) || svc != SVC_STACK_TOP - 16)
		return false;
	if ((intrwait ? word(v, sp + 4) : v->r[14]) != R_SWI_RET)
		return false;
	uint32_t spsr = word(v, svc), ret = word(v, svc + 12), mode = spsr & 0x1F;
	unsigned insn_bytes = spsr & 0x20 ? 2 : 4;
	if ((mode != 0x1F && mode != 0x10) || ret < 0x02000000 + insn_bytes || (ret & (insn_bytes - 1)))
		return false;
	if (intrwait) v->r[4] = word(v, sp);
	v->r[2] = word(v, frame);
	v->r[14] = word(v, frame + 4);
	v->r[13] = frame + 8;
	v->r[11] = word(v, svc + 4);
	v->r[12] = word(v, svc + 8);
	v->bank[BANK_SVC][5] = SVC_STACK_TOP;
	v->bank[BANK_SVC][6] = ret;
	v->r[16] = spsr;
	v->r[17] = mode == 0x1F ? MODE_SYSTEM : BANK_USER;
	v->r[15] = ret - insn_bytes;
	v->r[18] = 0;
	return true;
}

static bool retail_irq_pc(uint32_t pc) {return pc >= R_IRQ_START && pc <= R_IRQ_EXIT;}
static bool arm_irq(const cpu_view *v) {return bank_of(v) == BANK_IRQ && (v->r[16] & 0x3F) == 0x12;}

static bool translate_irq(cpu_view *v, bool stub)
{
	uint32_t pc = v->r[15], sp = sp_of(v, BANK_IRQ), *lr = lr_of(v, BANK_IRQ);
	if (stub) {
		if (!arm_irq(v) || (pc & 3)) return false;
		/* Before PUSH or after POP the interrupted PC + 4 is still in LR_irq. */
		bool framed = pc != R_IRQ_START && pc != R_IRQ_EXIT;
		if (sp != (framed ? IRQ_FRAME : IRQ_STACK_TOP)) return false;
		if ((framed ? word(v, IRQ_STACK_TOP - 4) : *lr) < 0x4004) return false;
		if (pc == R_IRQ_CALL) {
			if (*lr != R_IRQ_RET) return false;
			*lr = B_IRQ_RET;
		}
		v->r[15] = pc - R_IRQ_START + B_IRQ_START;
		return true;
	}
	if (sp == IRQ_STACK_TOP && bank_of(v) != BANK_IRQ && *lr != R_IRQ_RET) return true;
	/* With any extra IRQ stack frame we cannot locate a spilled link register without guessing. */
	if (sp != IRQ_FRAME || *lr != R_IRQ_RET || word(v, IRQ_STACK_TOP - 4) < 0x4004) return false;
	if (bank_of(v) != BANK_IRQ && bank_of(v) != BANK_USER) return false;
	*lr = B_IRQ_RET;
	return true;
}

/* Plan the retail -> built-in register changes without touching the original state or work RAM. */
static bool plan(cpu_view *v)
{
	bool stub = retail_irq_pc(v->r[15]);
	if (v->r[15] < 0x4000 && !stub && !back_out(v)) return false;
	/* A live supervisor frame means a retail SWI is still on the call path. */
	return sp_of(v, BANK_SVC) == SVC_STACK_TOP && translate_irq(v, stub);
}

/* The CPU of a state from its bytes (false: not a complete state document) */
static bool view_of_state(const void *state, size_t len, cpu_view *v)
{
	const unsigned char *s = state, *end = s + len;
	const unsigned char *cpu = find(s, end, "cpu", 0x03, NULL);
	const unsigned char *regs = cpu ? find(cpu, end, "regs", 0x04, NULL) : NULL;
	const unsigned char *mod = cpu ? find(cpu, end, "regmod", 0x04, NULL) : NULL;
	const unsigned char *mem = find(s, end, "memory", 0x03, NULL);
	size_t n;
	const unsigned char *iw = mem ? find(mem, end, "iwram", 0x05, &n) : NULL;
	if (!regs || !mod || !iw || n != 5 + 0x8000)
		return false;
	char key[4];
	for (unsigned i = 0; i < 19 + 49; i++) {
		snprintf(key, sizeof(key), "%02u", i < 19 ? i : i - 19);   /* the core's array keys: "00", "01", ... */
		const unsigned char *x = find(i < 19 ? regs : mod, end, key, 0x10, NULL);
		if (!x) return false;
		if (i < 19) v->r[i] = le32(x); else v->bank[(i - 19) / 7][(i - 19) % 7] = le32(x);
	}
	v->iwram = iw + 5;
	return true;
}
static __attribute__((noinline)) bool translatable(const void *state, size_t len, cpu_view *v)
{
	return view_of_state(state, len, v) && plan(v);
}

static __attribute__((noinline)) gba_state_bios_verdict older_irq(const void *state, size_t len, cpu_view *v)
{
	if (!view_of_state(state, len, v)) return GBA_STATE_BIOS_LOAD;
	bool stub = retail_irq_pc(v->r[15]) && arm_irq(v);
	bool handler = *lr_of(v, BANK_IRQ) == R_IRQ_RET &&
	               (bank_of(v) == BANK_IRQ || sp_of(v, BANK_IRQ) <= IRQ_FRAME);
	if (!stub && !handler) return GBA_STATE_BIOS_LOAD;
	return plan(v) ? GBA_STATE_BIOS_TRANSLATE : GBA_STATE_BIOS_REFUSE;
}

/* The unstamped branch of 0.9.5's gba_state_bios_check, with the
 * Automatic image supplied explicitly. The oracle builds the release source. */
static BB_MENU_CODE gba_state_bios_verdict released_automatic(const void *state, size_t len,
                                                 const unsigned char *file, cpu_view *v)
{
	uint32_t pc;
	if (!halted_in_bios(state, len, &pc))
		return file ? GBA_STATE_BIOS_LOAD : older_irq(state, len, v);
	if (file && builtin_halt(pc) &&
	    memcmp(file + pc - 4, GBA_CORE(open_gba_bios_rom) + pc - 4, 4))
		return GBA_STATE_BIOS_USE_BUILTIN;
	if (!file && !builtin_halt(pc)) {
		if ((pc == 0x348 || pc == 0x1b4) && translatable(state, len, v))
			return GBA_STATE_BIOS_TRANSLATE;
		log_printf("gba state: older state halted at %04x, outside the built-in BIOS; not loaded\n", (unsigned)pc);
		return GBA_STATE_BIOS_REFUSE;
	}
	return GBA_STATE_BIOS_LOAD;
}

/* Owned from the save service's preflight until it calls restore or cancels.
 * Rewind frames belong to the current firmware and never stage a file. */
static struct {
	const void *state;
	size_t len;
	unsigned char *file;
	cpu_view *translation;
	gba_state_bios_verdict verdict;
} pending;

/* The checked state contributes its extra data only after the core load succeeds. */
static const void *checked;
static size_t checked_len;

void gba_state_bios_clear(void)
{
	free(pending.file);
	free(pending.translation);
	pending.file = NULL;
	pending.translation = NULL;
	pending.state = NULL;
	checked = NULL;
}

static const unsigned char *read_stamp(const void *state, size_t len)
{
	const unsigned char *p = stamp_at(state, len);
	return p && !memcmp(p, magic, sizeof(magic)) ? p : NULL;
}

static bool stamp_matches(const unsigned char *p, unsigned kind, uint32_t crc)
{
	return p[10] == kind && (kind == KIND_BUILTIN || le32(p + 12) == crc);
}

BB_MENU_CODE gba_state_bios_verdict gba_state_bios_prepare(const void *state, size_t len, const char **why)
{
	gba_state_bios_clear();
	*why = NULL;
	const unsigned char *p = read_stamp(state, len);
	const char *reason = text_missing;
	cpu_view translation;
	gba_state_bios_verdict verdict, install;
	if (!p) {
		bool forced = forces_builtin();
		const unsigned char *file = forced ? NULL : automatic_resident ? GBA_CORE(bios_rom) : automatic_copy;
		if (file && !memcmp(file, GBA_CORE(open_gba_bios_rom), GBA_BIOS_SIZE)) file = NULL;
		if (!forced && automatic_unavailable) {
			*why = text_memory;
			return GBA_STATE_BIOS_REFUSE;
		}
		verdict = released_automatic(state, len, file, &translation);
		/* LOAD in the released decision means the Automatic image. The
		 * current session may be using something else after an override. */
		install = verdict;
		if (verdict == GBA_STATE_BIOS_LOAD && !automatic_resident)
			install = file ? GBA_STATE_BIOS_USE_FILE : GBA_STATE_BIOS_USE_BUILTIN;
	} else {
		uint32_t crc, saved = le32(p + 12);
		unsigned kind = current(&crc);
		if (kind == KIND_FILE) reason = text_other;
		if (stamp_matches(p, kind, crc))
			verdict = GBA_STATE_BIOS_LOAD;
		else if (p[10] == KIND_BUILTIN)
			verdict = GBA_STATE_BIOS_USE_BUILTIN;
		else if ((pending.file = file_bios(saved)))
			verdict = GBA_STATE_BIOS_USE_FILE;
		else if (saved == GBA_RETAIL_CRC && translatable(state, len, &translation))
			verdict = GBA_STATE_BIOS_TRANSLATE;
		else {
			if (saved == GBA_RETAIL_CRC)
				log_printf("gba state: made with the retail BIOS inside one of its routines; not loaded\n");
			else
				log_printf("gba state: made with a BIOS file (crc %08x) that is not here; not loaded\n", (unsigned)saved);
			verdict = GBA_STATE_BIOS_REFUSE;
		}
		install = verdict;
	}
	/* Automatic borrows the boot image until a restore would replace it. */
	if (automatic_resident && !forces_builtin() && install != GBA_STATE_BIOS_LOAD && install != GBA_STATE_BIOS_REFUSE) {
		automatic_copy = malloc(GBA_BIOS_SIZE);
		if (!automatic_copy) {
			gba_state_bios_clear();
			*why = text_memory;
			return GBA_STATE_BIOS_REFUSE;
		}
		memcpy(automatic_copy, GBA_CORE(bios_rom), GBA_BIOS_SIZE);
		automatic_resident = false;
	}
	if (install != GBA_STATE_BIOS_USE_FILE) gba_state_bios_clear();
	if (install == GBA_STATE_BIOS_TRANSLATE) {
		pending.translation = malloc(sizeof(translation));
		if (pending.translation) *pending.translation = translation;
		else verdict = GBA_STATE_BIOS_REFUSE;
	}
	if (verdict == GBA_STATE_BIOS_REFUSE)
		*why = reason;
	else {
		pending.state = state;
		pending.len = len;
		pending.verdict = install;
	}
	return verdict;
}

static __attribute__((noinline)) gba_state_bios_verdict verdict_of(const void *state, size_t len, const char **why);

/* SAME tells the caller to finish the restore even when the BIOS image stays in place. */
gba_state_bios_verdict gba_state_bios_check(const void *state, size_t len, const char **why)
{
	gba_state_bios_verdict v = verdict_of(state, len, why);
	checked = v == GBA_STATE_BIOS_REFUSE ? NULL : state;
	checked_len = len;
	return v == GBA_STATE_BIOS_LOAD ? GBA_STATE_BIOS_SAME : v;
}

static gba_state_bios_verdict verdict_of(const void *state, size_t len, const char **why)
{
	*why = NULL;
	if (!pending.state) {
		const unsigned char *p = read_stamp(state, len);
		uint32_t crc;
		unsigned kind = current(&crc);
		if (p && stamp_matches(p, kind, crc)) return GBA_STATE_BIOS_LOAD;
	} else if (state == pending.state && len == pending.len) {
		pending.state = NULL;
		return pending.verdict;
	}
	gba_state_bios_clear();
	*why = text_missing;
	return GBA_STATE_BIOS_REFUSE;
}

/* The dynarec's first ROM-cache watermark, before any switch: each switch translates the SWI entry again from it. */
static uint32_t watermark;
static bool watermark_known;

static void use(const unsigned char *image)
{
	memcpy(GBA_CORE(bios_rom), image, GBA_BIOS_SIZE);
	id_known = false;
	if (GBA_CORE(dynarec_enable)) {
		/* Translations of the old BIOS go, and the pre-translated SWI entry is made again from the new one, at the
		 * same place every time (init_bios_hooks' four lines: calling it would link its unused standalone copy into
		 * the pinned GBA text). */
		if (!watermark_known) {watermark = GBA_CORE(rom_cache_watermark); watermark_known = true;}
		GBA_CORE(flush_dynarec_caches)();
		GBA_CORE(rom_cache_watermark) = watermark;
		GBA_CORE(rom_translation_ptr) = &GBA_CORE(rom_translation_cache)[GBA_CORE(rom_cache_watermark)];
		GBA_CORE(last_rom_translation_ptr) = GBA_CORE(rom_translation_ptr);
		GBA_CORE(bios_swi_entrypoint) = GBA_CORE(block_lookup_address_arm)(0x8);
		GBA_CORE(rom_cache_watermark) = (uint32_t)(GBA_CORE(rom_translation_ptr) - GBA_CORE(rom_translation_cache));
	}
}

static BB_MENU_CODE void clear_automatic(void)
{
	free(automatic_copy);
	automatic_copy = NULL;
	automatic_resident = automatic_unavailable = false;
	requested = 0;requested_file[0] = 0;launch_failed = watermark_known = id_known = false;gba_state_bios_clear();
}

void gba_state_bios_session(void) {clear_automatic();}

static BB_MENU_CODE bool switch_to_file(void)
{
	const unsigned char *image = pending.file ? pending.file : automatic_copy;
	if (!image) return false;
	log_printf("gba state: made with the BIOS file; switching to it\n");
	if (memcmp(GBA_CORE(bios_rom), image, GBA_BIOS_SIZE)) use(image);
	gba_state_bios_clear();
	return true;
}

static __attribute__((noinline)) bool switch_body(gba_state_bios_verdict verdict)
{
	pending.state = NULL;
	if (verdict == GBA_STATE_BIOS_USE_BUILTIN) {
		log_printf("gba state: made with the built-in BIOS; switching to it\n");
		if (memcmp(GBA_CORE(bios_rom), GBA_CORE(open_gba_bios_rom), GBA_BIOS_SIZE))
			use(GBA_CORE(open_gba_bios_rom));
		return true;
	}
	if (verdict == GBA_STATE_BIOS_TRANSLATE && pending.translation) {
		const cpu_view *v = pending.translation;
		log_printf("gba state: made with the retail BIOS; translated to the built-in BIOS (pc %08x -> %08x)\n",
		           (unsigned)GBA_CORE(reg)[15], (unsigned)v->r[15]);
		memcpy(GBA_CORE(reg), v->r, sizeof(v->r));
		memcpy(GBA_CORE(reg_mode), v->bank, sizeof(v->bank));
		use(GBA_CORE(open_gba_bios_rom));
		gba_state_bios_clear();
		return true;
	}
	if (verdict == GBA_STATE_BIOS_USE_FILE) return switch_to_file();
	return verdict == GBA_STATE_BIOS_LOAD || verdict == GBA_STATE_BIOS_SAME;
}

bool gba_state_bios_switch(gba_state_bios_verdict verdict)
{
	if (checked) {   /* the state that was just loaded: what the core's state leaves out goes back in */
		gba_state_extra((void *)checked, checked_len, false);
		checked = NULL;
	}
	return switch_body(verdict);
}
