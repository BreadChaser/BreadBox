#!/usr/bin/env bash
# The real PlayStation cheat engine (core/libpcsxcore/cheat.c, ApplyCheats) and the core's own retro_cheat_reset/set
# (compiled from core/frontend/libretro.c as written) under the frontend's undo (systems/ps1/cheat_undo.c): a cheat that
# patches an instruction or a value is put back when it goes off.
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/ps1undo.XXXXXX")
python3 - "$root" "$work" <<'PY'
import re, sys
from pathlib import Path
root, work = Path(sys.argv[1]), Path(sys.argv[2])
src = (root / 'core/frontend/libretro.c').read_text()
a = src.index('/* cheats */\nvoid retro_cheat_reset')
b = src.index('// just in case, maybe a win-rt port')
glue = src[a:b]
define = [l for l in src.splitlines() if l.startswith('#define ISHEXDEC')][0]
(work / 'glue.c').write_text('''#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "psxcommon.h"
#include "r3000a.h"
#include "cheat.h"
%s
#define LogErr(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
%s
void core_frame(void) { ApplyCheats(); }
''' % (define, glue))
PY
cat > "$work/main.c" <<'E2'
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "cheat_undo.h"
void retro_cheat_reset(void);
void retro_cheat_set(unsigned, bool, const char *);
void core_frame(void);
extern unsigned char *ram_base(void);
static unsigned invalidated;
static void inval(uint32_t off, unsigned n) { (void)off; (void)n; invalidated++; }
static unsigned char *R;
static cheat_undo *U;
static unsigned r16(unsigned o) { return R[o] | R[o + 1] << 8; }
static void w16(unsigned o, unsigned v) { R[o] = v; R[o + 1] = v >> 8; }
/* what the frontend's apply() does with the codes that are on */
static void apply(const char *const *codes, int n, unsigned char *ram)
{
	cheat_undo_sync(&U, codes, n, ram, inval);
	retro_cheat_reset();
	for (int i = 0; i < n; i++)
		retro_cheat_set((unsigned)i, true, codes[i]);
}
int main(void)
{
	R = ram_base();
	/* Freeze timer: a nop (2400) written over an instruction half-word, as Crash Team Racing's code does */
	w16(0x35012, 0xAEA2);
	const char *freeze[] = { "80035012+2400" };
	apply(freeze, 1, R);
	core_frame();
	assert(r16(0x35012) == 0x2400);
	core_frame();
	w16(0x35012, 0xAEA2);   /* (the game cannot change it; checking the cheat keeps writing) */
	core_frame();
	assert(r16(0x35012) == 0x2400);
	apply(NULL, 0, R);      /* off */
	assert(r16(0x35012) == 0xAEA2 && invalidated == 1);   /* put back, and the translated code dropped */
	core_frame();
	assert(r16(0x35012) == 0xAEA2);
	/* 8 bit value, two codes at once; one goes off, the other stays */
	R[0x100] = 3; w16(0x200, 0x1111);
	const char *two[] = { "30000100+0063", "80000200+2222" };
	apply(two, 2, R);
	core_frame();
	assert(R[0x100] == 0x63 && r16(0x200) == 0x2222);
	const char *one[] = { "80000200+2222" };
	apply(one, 1, R);
	core_frame();
	assert(R[0x100] == 3 && r16(0x200) == 0x2222);
	/* a value the game has changed since is the game's: not put back */
	w16(0x200, 0x0007);
	apply(NULL, 0, R);
	core_frame();
	assert(r16(0x200) == 0x0007);
	/* on from the game's start (no RAM yet): nothing was seen, nothing is put back, and later syncs do not invent it */
	R[0x100] = 9;
	apply(two, 2, NULL);
	core_frame();
	assert(R[0x100] == 0x63);
	apply(one, 1, R);
	core_frame();
	assert(R[0x100] == 0x63);
	/* a state loaded: the bytes remembered are another moment's; the cheat stays known, nothing is put back for it */
	R[0x100] = 4;
	apply(two, 2, R);
	core_frame();
	assert(R[0x100] == 0x63);
	cheat_undo_clear_saved(U);
	R[0x100] = 0x63; w16(0x200, 0x2222);
	apply(NULL, 0, R);
	assert(R[0x100] == 0x63 && r16(0x200) == 0x2222);
	cheat_undo_forget(&U);
	retro_cheat_reset();
	puts("PS1 cheats: the real engine's writes are put back when a cheat goes off PASS");
	return 0;
}
E2
cat > "$work/stubs.c" <<'E3'
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "psxcommon.h"
#include "r3000a.h"
psxRegisters psxRegs;
unsigned short in_keystate[8];
static unsigned char memory[0x200000];
unsigned char *ram_base(void) { psxRegs.ptrs.psxM = memory; return memory; }
void SysPrintf(const char *fmt, ...) { (void)fmt; }
void trim(char *s) { (void)s; }
E3
inc="-I$root/core/libpcsxcore -I$root/core -I$root/core/include -I$root/core/frontend -I$root/core/deps/libretro-common/include -I$root/systems/ps1 -I$root/include/breadbox -DHAVE_LIBRETRO"
cc -std=gnu11 -w -g -fsanitize=address,undefined $inc "$work/main.c" "$work/stubs.c" "$work/glue.c" "$root/core/libpcsxcore/cheat.c" "$root/systems/ps1/cheat_undo.c" -o "$work/undo"
"$work/undo"
