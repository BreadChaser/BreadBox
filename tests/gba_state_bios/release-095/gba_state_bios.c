/* GPL-2.0-or-later. Which GBA BIOS a postcard or Continue point was made with.
 *
 * The app runs the BIOS file (sdmc:/3ds/BreadBox/bios/gba_bios.bin) when it is there, else its built-in replacement.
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
 * States made before stamps (0.9.4 and older): a CPU halted inside the BIOS shows which BIOS it was: the built-in BIOS
 * halts only at four places (its HALTCNT writes). Halted at one of those under a BIOS file that differs there: switch
 * to the built-in BIOS; halted where the retail BIOS halts, under the built-in one: translate; halted anywhere else in
 * the BIOS under the built-in one: refuse. Otherwise load as before.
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
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "gba_state_bios.h"
#include "cold_code.h"
#ifdef __3DS__
#include "app_log.h"
#else
#define log_printf(...) ((void)0)
#endif
BB_MENU_OBJECT;   /* runs only when a postcard or Continue point is saved or loaded */
#ifndef GBA_CORE
#define GBA_CORE(name) gpsp_##name
#endif
extern unsigned char GBA_CORE(bios_rom)[16384], GBA_CORE(open_gba_bios_rom)[16384];
extern int GBA_CORE(dynarec_enable);
extern bool GBA_CORE(gamepak_header_nonstandard), GBA_CORE(require_m1_hle_bios);
void GBA_CORE(flush_dynarec_caches)(void);
extern unsigned char *GBA_CORE(rom_translation_ptr), *GBA_CORE(last_rom_translation_ptr), *GBA_CORE(rom_translation_cache);
extern unsigned char *GBA_CORE(bios_swi_entrypoint);
extern uint32_t GBA_CORE(rom_cache_watermark);
extern uint32_t GBA_CORE(reg)[64], GBA_CORE(reg_mode)[7][7];
extern unsigned char GBA_CORE(iwram)[];
unsigned char *GBA_CORE(block_lookup_address_arm)(uint32_t pc);

static const char magic[10] = {'B', 'B', 'G', 'B', 'A', 'B', 'I', 'O', 'S', '1'};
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
static unsigned current(uint32_t *crc)
{
	if (!id_known) {
		id_kind = memcmp(GBA_CORE(bios_rom), GBA_CORE(open_gba_bios_rom), 16384) ? KIND_FILE : KIND_BUILTIN;
		id_crc = id_kind == KIND_FILE ? crc32_of(GBA_CORE(bios_rom), 16384) : 0;
		id_known = true;
	}
	*crc = id_crc;
	return id_kind;
}
/* The retail GBA BIOS, known by its well-known CRC-32 (never by size or name); any other file is unknown here. The host
 * test builds with its stand-in's (a BIOS written with the retail layout: the retail file is not redistributable). */
#ifndef GBA_RETAIL_CRC
#define GBA_RETAIL_CRC 0x81977335u
#endif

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

void gba_state_bios_stamp(void *state, size_t len)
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

/* The reason texts (wording is the owner's decision). */
static const char text_missing[] =
	"This save point was made with the GBA BIOS file. Put gba_bios.bin back in /3ds/BreadBox/bios/ to load it.";
static const char text_other[] =
	"This save point was made with a different GBA BIOS file. Put that gba_bios.bin in /3ds/BreadBox/bios/ to load it.";
static const char text_continue[] =
	"Your Continue point was made with a GBA BIOS file that is not on the SD card now. "
	"Put that gba_bios.bin back in /3ds/BreadBox/bios/ to continue. Your Continue point and saves are kept.";
const char *gba_state_bios_continue_text(void) {return text_continue;}
/* the one-line form of both load reasons, for the game screen outside the pause (a single 312 px line) */
static const char text_brief[] = "Needs the GBA BIOS file it was made with.";
const char *gba_state_bios_brief(void) {return text_brief;}

static const char *folder = "sdmc:/3ds/BreadBox/bios";
void gba_state_bios_folder(const char *dir) {folder = dir;}

/* The BIOS file on the SD card if it is a usable one with this CRC-32 (the core only uses a file whose first byte is
 * 0x18, and never for cartridges it forces onto the built-in BIOS). Returns a 16 KiB copy to free, or NULL. */
static unsigned char *file_bios(uint32_t want)
{
	if (GBA_CORE(gamepak_header_nonstandard) || GBA_CORE(require_m1_hle_bios))
		return NULL;
	char path[256];
	if (snprintf(path, sizeof(path), "%s/gba_bios.bin", folder) >= (int)sizeof(path))
		return NULL;
	unsigned char *buf = malloc(16384);
	FILE *f = buf ? fopen(path, "rb") : NULL;
	size_t n = f ? fread(buf, 1, 16384, f) : 0;
	if (f) fclose(f);
	if (n != 16384 || buf[0] != 0x18 || crc32_of(buf, 16384) != want) {free(buf); return NULL;}
	return buf;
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
	if (!r15 || !r18 || le32(r18) != 1 || le32(r15) >= 0x4000)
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
/* ... and from the loaded core */
static void view_of_core(cpu_view *v)
{
	memcpy(v->r, GBA_CORE(reg), sizeof(v->r));
	memcpy(v->bank, GBA_CORE(reg_mode), sizeof(v->bank));
	v->iwram = GBA_CORE(iwram) + 0x8000;
}
static bool translatable(const void *state, size_t len)
{
	cpu_view v;
	return view_of_state(state, len, &v) && plan(&v);
}
/* An unstamped state in the retail IRQ stub or a handler with its return address still in LR_irq. */
static gba_state_bios_verdict older_irq(const void *state, size_t len, const char **why)
{
	cpu_view v;
	if (!view_of_state(state, len, &v)) return GBA_STATE_BIOS_LOAD;
	bool stub = retail_irq_pc(v.r[15]) && arm_irq(&v);
	bool handler = *lr_of(&v, BANK_IRQ) == R_IRQ_RET &&
	               (bank_of(&v) == BANK_IRQ || sp_of(&v, BANK_IRQ) <= IRQ_FRAME);
	if (!stub && !handler) return GBA_STATE_BIOS_LOAD;
	if (plan(&v)) return GBA_STATE_BIOS_TRANSLATE;
	*why = text_missing;
	return GBA_STATE_BIOS_REFUSE;
}

static unsigned char *pending;   /* a verified BIOS file waiting for gba_state_bios_switch */

gba_state_bios_verdict gba_state_bios_check(const void *state, size_t len, const char **why)
{
	*why = NULL;
	uint32_t crc;
	unsigned kind = current(&crc);
	const unsigned char *p = stamp_at(state, len);
	if (!p || memcmp(p, magic, sizeof(magic))) {   /* made before stamps */
		uint32_t pc;
		if (!halted_in_bios(state, len, &pc))
			return kind == KIND_BUILTIN ? older_irq(state, len, why) : GBA_STATE_BIOS_LOAD;
		if (kind == KIND_FILE && builtin_halt(pc) &&
		    memcmp(GBA_CORE(bios_rom) + pc - 4, GBA_CORE(open_gba_bios_rom) + pc - 4, 4))
			return GBA_STATE_BIOS_USE_BUILTIN;
		if (kind == KIND_BUILTIN && !builtin_halt(pc)) {
			if ((pc == 0x348 || pc == 0x1b4) && translatable(state, len))   /* where the retail BIOS waits */
				return GBA_STATE_BIOS_TRANSLATE;
			log_printf("gba state: older state halted at %04x, outside the built-in BIOS; not loaded\n", (unsigned)pc);
			*why = text_missing;
			return GBA_STATE_BIOS_REFUSE;
		}
		return GBA_STATE_BIOS_LOAD;
	}
	uint32_t saved = le32(p + 12);
	if (p[10] == kind && (kind == KIND_BUILTIN || saved == crc))
		return GBA_STATE_BIOS_LOAD;
	if (p[10] == KIND_BUILTIN)
		return GBA_STATE_BIOS_USE_BUILTIN;
	unsigned char *file = file_bios(saved);
	if (file) {   /* kept for gba_state_bios_switch: the file the check verified is the one switched to */
		free(pending);
		pending = file;
		return GBA_STATE_BIOS_USE_FILE;
	}
	if (saved == GBA_RETAIL_CRC) {
		if (translatable(state, len))
			return GBA_STATE_BIOS_TRANSLATE;
		log_printf("gba state: made with the retail BIOS inside one of its routines; not loaded\n");
	} else
		log_printf("gba state: made with a BIOS file (crc %08x) that is not here; not loaded\n", (unsigned)saved);
	*why = kind == KIND_FILE ? text_other : text_missing;
	return GBA_STATE_BIOS_REFUSE;
}

/* The dynarec's first ROM-cache watermark, before any switch: each switch translates the SWI entry again from it. */
static uint32_t watermark;
static bool watermark_known;

static void use(const unsigned char *image)
{
	memcpy(GBA_CORE(bios_rom), image, 16384);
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

void gba_state_bios_session(void) {watermark_known = id_known = false; free(pending); pending = NULL;}

bool gba_state_bios_switch(gba_state_bios_verdict verdict)
{
	if (verdict == GBA_STATE_BIOS_USE_BUILTIN) {
		log_printf("gba state: made with the built-in BIOS; switching to it\n");
		use(GBA_CORE(open_gba_bios_rom));
		return true;
	}
	if (verdict == GBA_STATE_BIOS_TRANSLATE) {
		cpu_view v;
		view_of_core(&v);
		unsigned old_pc = (unsigned)v.r[15];
		if (!plan(&v))
			return false;
		memcpy(GBA_CORE(reg), v.r, sizeof(v.r));
		memcpy(GBA_CORE(reg_mode), v.bank, sizeof(v.bank));
		log_printf("gba state: made with the retail BIOS; translated to the built-in BIOS (pc %08x -> %08x)\n",
		           old_pc, (unsigned)v.r[15]);
		use(GBA_CORE(open_gba_bios_rom));
		return true;
	}
	if (verdict == GBA_STATE_BIOS_USE_FILE && pending) {
		log_printf("gba state: made with the BIOS file; switching to it\n");
		use(pending);
		free(pending);
		pending = NULL;
		return true;
	}
	return verdict == GBA_STATE_BIOS_LOAD;
}
