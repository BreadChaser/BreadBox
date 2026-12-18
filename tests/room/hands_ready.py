#!/usr/bin/env python3
"""Exercise production hands loading, the per-pull draw choice, and release."""
from pathlib import Path
import subprocess, tempfile

r = Path(__file__).resolve().parents[2]
s = (r / 'app/ui/room_hands.c').read_text()
scene = (r / 'app/ui/shelf_scene.c').read_text()
box = scene[scene.index('static BB_MENU_CODE bool box_in_hands'):]
box = box[:box.index('\n') + 1]   # the one line: the pulled box is carried by the hands only when their file is there
a = s.index('bool room_hands_preload_step(void)')
b = s.index('void room_hands_release(void)')
file = next(line for line in s.splitlines() if line.startswith('const hands_file *room_hands_file('))
code = file + '\n' + s[a:b]
prefix = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t u64;
#define SYSCLOCK_ARM11 1000000ull
enum { BB_LATER_IDLE, BB_LATER_QUEUED, BB_LATER_READING, BB_LATER_DONE, BB_LATER_FAILED };
typedef struct bb_later_file { const char *path; void *buf; size_t size; int state; void (*after)(struct bb_later_file *); } bb_later_file;
typedef struct { int state; } bb_later_task;
typedef struct { int x; } hands_file;
static struct { bool tried, ok, late, skip; hands_file f; } H;
static struct { bb_later_file job, props; bool on; } pre;
static bb_later_task cpu;
static int load_parts, reads, loads;
static bool room_show_hands, hands_parsed, props_parsed, hands_prepare_mitten, fail_load;
static float prepare_ms = 1.5f;
static struct { int hand_glove; } g_cfg;
#define HAND_MITTENS 1
#define HANDS_PATH "hands"
#define PROPS_PATH "props"
static bool bb_later_done(bb_later_task *t) { (void)t; return true; }
static void bb_later_read_first(bb_later_file *f) { f->state = BB_LATER_QUEUED; reads++; }   /* ahead of the after-game bookkeeping */
static int bb_later_state(bb_later_file *f) { return f->state; }
static u64 clock_now = 1000000;
static u64 svcGetSystemTick(void) { return clock_now; }
static void frame(void) { clock_now += 20000; }   /* a display frame: more than the 8 ms one preload step per frame allows */
static void parse_hands(bb_later_file *f) { (void)f; }
static void parse_props(bb_later_file *f) { (void)f; }
static bool hands_prepare_step(void *f) { (void)f; return true; }
static bool load_next(void) { int part = load_parts++; loads++; return !(fail_load && part == 1); }
/* what the real release does to the answer: everything back to zero */
static void room_hands_release(void) { memset(&H, 0, sizeof(H)); memset(&pre, 0, sizeof(pre)); load_parts = 0; }
#define BB_MENU_CODE
typedef struct { int x; } shelf_box;
'''
main = r'''
static void later_thread_done(void) { if (pre.on) { pre.job.state = BB_LATER_DONE; pre.props.state = BB_LATER_DONE; } }
int main(void)
{
 /* the menu asks before anything was read: loading, the files are being read by the later thread (never here) */
 assert(!room_hands_loaded() && !room_hands_failed() && !room_hands_open() && reads == 2 && pre.on);
 frame();
 assert(!room_hands_open() && reads == 2);   /* asking again does not read again */
 /* the take-out stops waiting: nothing is cancelled, cleared or restarted; the load goes on and the next pull can use it */
 room_hands_set_late();
 assert(room_hands_late() && pre.on && reads == 2 && pre.job.state == BB_LATER_QUEUED);
 later_thread_done();
 for (int i = 0; i < 10 && !room_hands_loaded(); i++) { frame(); (void)room_hands_open(); }   /* a part a frame */
 assert(room_hands_loaded() && loads == 5 && room_hands_open());
 room_hands_pull(false);   /* a pull that started without them draws none even though they are there now */
 assert(room_hands_loaded() && !room_hands_open());
 room_hands_pull(true);
 assert(room_hands_open());
 room_hands_release();   /* a game starts: everything back to loading, the first box waits again */
 assert(!room_hands_loaded() && !room_hands_failed() && !room_hands_late());
 /* a load that fails: failed, never tried again for this menu */
 reads = loads = 0; fail_load = true;
 frame(); assert(!room_hands_open() && reads == 2);
 later_thread_done();
 for (int i = 0; i < 10 && !room_hands_failed(); i++) { frame(); (void)room_hands_preload_step(); }
 assert(room_hands_failed() && !room_hands_loaded() && !room_hands_open());
 int r0 = reads, l0 = loads;
 for (int i = 0; i < 50; i++) { frame(); (void)room_hands_preload_step(); assert(!room_hands_open() && room_hands_failed()); }
 assert(reads == r0 && loads == l0);   /* no new read, no new load: the take-out is not stalled again and again */
 room_hands_release();   /* the next menu (after a game) tries afresh */
 /* one step a frame, whoever asks: a draw path asks several times (both eyes, the box, the hands) and must not load the five parts in one frame */
 fail_load = false; reads = loads = 0;
 frame(); (void)room_hands_open(); later_thread_done();
 frame(); (void)room_hands_open(); (void)room_hands_open(); (void)room_hands_preload_step(); (void)room_hands_open();
 assert(loads == 1);   /* four asks in one frame: one part */
 frame(); (void)room_hands_open();
 assert(loads == 2);
 /* the Collection is entered again: the first box waits again */
 room_hands_set_late(); room_hands_late_clear();
 assert(!room_hands_late());
 /* the pulled box stays on the shelf unless the hands carry it */
 assert(box_in_hands_test());
 puts("hands preload: loading / loaded / failed, a late take-out cancels nothing, a pull without them draws none, one step a frame PASS");
 return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    p = Path(d) / 'test.c'
    p.write_text(prefix + code + box + '\nstatic bool box_in_hands_test(void)\n{\n shelf_box a = {0}, b = {0};\n H.ok = true; room_hands_pull(false);\n if (box_in_hands(&a, &a)) return false;   /* no hands: the box stays in its slot */\n room_hands_pull(true);\n return box_in_hands(&a, &a) && !box_in_hands(&b, &a);\n}\n' + main)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=address,undefined', str(p), '-o', f'{d}/test'], check=True)
    print(subprocess.check_output([f'{d}/test'], text=True), end='')
