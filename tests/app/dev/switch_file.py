#!/usr/bin/env python3
"""The startup test switches (launch arguments and switches.txt). The production code is cut out of
app/ui/main.c, with its own variables, and run against real files in both configurations:
- a developer build reads only BreadBox's own switches.txt. A PSX3D switches.txt alone must leave the remote off
  (a former PSX3D tester once had the remote on, and updates silently off, without knowing).
  APP_LEGACY_PSX3D_ROOT is defined here so any code that reached for the PSX3D file would find it.
- a release build (BB_DEV_REMOTE=0) obeys no word at all, from either place: every variable keeps its default."""
import re, subprocess, tempfile
from pathlib import Path
root = Path(__file__).resolve().parents[3]
src = (root / 'app/ui/main.c').read_text()
a = src.index('float sw_slider = -1;')
code = src[a:src.index('\nfloat slider_get', a)]
# Startup reaches the parsers through the gate only.
assert src.count('startup_switches(argc, argv);') == 1
outside = src.replace(code, '')
assert 'parse_switches(' not in outside and 'parse_switch_file(' not in outside, 'a parser is called past startup_switches'
# Every word the parser compares with, so a new switch is covered without touching this test.
words = re.findall(r'str(?:n)?cmp\((?:a|word), "([^"]+)"', code)
assert len(words) > 70 and {'gldbg=', 'rtt=old', 'rttcache=old', 'minimal', 'game=', 'bench'} <= set(words), words
sample = {'pmu=': 'pmu=1,2', 'o:': 'o:frameskip_type=disabled', 'slider=': 'slider=0.5'}
line = ' '.join(sample.get(w, w + '7' if w.endswith('=') else w) for w in words)
names = sorted(set(re.findall(r'\b(sw_\w+)\b(?=[^;{}()]*;)', code[:code.index('#if BB_DEV_REMOTE')])))
assert {'sw_gldbg', 'sw_game', 'sw_opt', 'sw_wsscreen', 'sw_gpu_async'} <= set(names), names
names = [n for n in names if n != 'sw_sdlag_ms']   # BB_SD_LAG builds only
harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PSX3D_DIR "bb"
#define BBP_ROOT "bb"
#include "bb_paths.h"
#include "gpu_pica_debug.h"
#define APP_LEGACY_PSX3D_ROOT "psx"
#define BB_LATE_BSS
enum { PICA_SUBMIT_STATE = 1, PICA_SUBMIT_CLIP = 2, PICA_SUBMIT_TEX = 4 };
int psx3d_idle_skip = 1, gs_defer = 1, gs_cap_auto = 1, psx3d_skipgate = 1;
unsigned pica_submit = 7, pica_prims = 7;
bool pica_texmemo = true, pica_texmask = true;
static bool dev_remote, dev_bench, dev_bench_home, authorized;
static char dev_token[96], dev_update_url[256];
static int other;   /* words handed to the recorder and the systems */
#if BB_DEV_REMOTE
static bool clip_switch(const char *word) { (void)word; other++; return false; }
static bool bb_system_switch(const char *word) { (void)word; other++; return false; }
static void dev_authorize(void) { authorized = true; }
#endif
''' + code + r'''
static void put(const char *path, const char *text) { FILE *f = fopen(path, "w"); assert(f); fputs(text, f); fclose(f); }
static size_t state(char *to)
{
	char *p = to;
#define KEEP(v) (memcpy(p, &v, sizeof(v)), p += sizeof(v))
	KEEP_ALL
	KEEP(psx3d_idle_skip); KEEP(gs_defer); KEEP(gs_cap_auto); KEEP(psx3d_skipgate); KEEP(pica_submit); KEEP(pica_prims);
	KEEP(pica_texmemo); KEEP(pica_texmask); KEEP(dev_remote); KEEP(dev_bench); KEEP(dev_bench_home); KEEP(authorized);
	KEEP(dev_token); KEEP(dev_update_url); KEEP(other);
	return p - to;
}
int main(int argc, char **argv)
{
	static char before[4096], after[4096];
	size_t size = state(before);
#if BB_DEV_REMOTE
	(void)argc;
	startup_switches(1, argv);
	assert(!dev_remote && !dev_token[0]);
	/* PSX3D's file alone: the remote stays off, no token, nothing parsed */
	put("psx/switches.txt", "remote token=psx-fake nosound");
	authorized = false; startup_switches(1, argv);
	assert(!dev_remote && !dev_token[0] && !authorized && !other && !sw_nosound);
	/* BreadBox's own file turns it on, with its own token, whether PSX3D's file is there or not */
	put("bb/switches.txt", "remote token=bb-fake gldbg=5");
	startup_switches(1, argv);
	assert(dev_remote && !strcmp(dev_token, "bb-fake") && authorized && sw_gldbg == 5);
	/* and launch arguments still work */
	char *words[] = { argv[0], "gldbg=9", "nosound", "game=Tekken" };
	sw_gldbg = 0; remove("bb/switches.txt");
	startup_switches(4, words);
	assert(sw_gldbg == 9 && sw_nosound && !strcmp(sw_game, "Tekken"));
	state(after); assert(memcmp(before, after, size));
	puts("switches.txt: only BreadBox's own file counts: PASS");
#else
	put("psx/switches.txt", ALL_WORDS);
	put("bb/switches.txt", "remote token=bb-fake update=http://console.invalid/ " ALL_WORDS);
	assert(argc > 70);   /* every word as a launch argument too */
	startup_switches(argc, argv);
	for (int i = 1; i < argc; i++) debug_parse_switch(argv[i]);
	assert(state(after) == size && !memcmp(before, after, size));
	printf("release build: %d test switches ignored, every default kept: PASS\n", argc - 1);
#endif
	return 0;
}
'''
harness = harness.replace('KEEP_ALL', ' '.join(f'KEEP({n});' for n in names))
harness = harness.replace('ALL_WORDS', '"' + line + '"')
for remote in (1, 0):
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        (d / 'bb').mkdir(); (d / 'psx').mkdir()
        (d / 't.c').write_text(harness)
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', f'-DBB_DEV_REMOTE={remote}',
                        '-I' + str(root / 'include/breadbox'), '-I' + str(root / 'core/plugins/gpu_pica'), str(d / 't.c'), '-o', str(d / 't')], check=True)
        subprocess.run([str(d / 't'), *(line.split() if not remote else ())], cwd=d, check=True)
