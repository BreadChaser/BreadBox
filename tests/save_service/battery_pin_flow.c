/* The real rewind engine (systems/common/retro_rewind.c, worker thread and all), the real save service with its battery writer
 * and battery_pin.c's real hooks, in one process: what the battery pin guarantees when an older game runs over the save.
 * It first runs every case of battery_pin.c (same harness), then the cases that need the engine or a failing card:
 *  - a second rewind session after a game save the writer has not seen yet: that save reaches the card (and the pin) first;
 *  - a core that answers BB_STATE_OTHER (untouched) arms nothing, whatever it restored;
 *  - a state save never waits for the writer (the guard is the comparison image inside the state); GPL-2.0-or-later. */
#define main pin_cases_main
#include "battery_pin.c"
#undef main
#include "retro_rewind.h"
#include <signal.h>
#include <pthread.h>
bool __real_history_add_quiet(const char *group, hist_kind_t kind, const char *ext, const void *data, size_t size);
static int stall_pin, in_pin, release_pin;   /* the writer's pin write waits here while stall_pin is set */
bool __wrap_history_add_quiet(const char *group, hist_kind_t kind, const char *ext, const void *data, size_t size)
{
 if (kind == HIST_CARD_PIN && __atomic_load_n(&stall_pin, __ATOMIC_ACQUIRE)) {
  __atomic_store_n(&in_pin, 1, __ATOMIC_RELEASE);
  while (!__atomic_load_n(&release_pin, __ATOMIC_ACQUIRE))
   usleep(1000);
 }
 return __real_history_add_quiet(group, kind, ext, data, size);
}

static size_t rw_size(void) { return 16; }
static bool rw_save(void *p, size_t n) { memset(p, 0, n); *(unsigned char *)p = position; return true; }
static unsigned char rw_battery = 0;   /* nonzero: the core's load puts this byte over its battery RAM (a game's older view) */
static bb_state_result rw_load(const void *p, size_t n) { (void)n; position = *(const unsigned char *)p; if (rw_battery) memset(ram, rw_battery, SAVE); return BB_STATE_OK; }
static const bb_rewind_ops rw_ops = { .size = rw_size, .save = rw_save, .load = rw_load };
static void rw_capture(void)   /* one capture: the interval's frames (the next step waits for the worker) */
{
 for (int f = 0; f < BB_REWIND_INTERVAL; f++)
  bb_rewind_capture();
}
static unsigned char card_byte(void)
{
 safe_format_t fmt = { .size = SAVE };
 safe_info_t info;
 unsigned char *p = safe_load("battery.sav", &fmt, 0, &info), v = p ? p[0] : 0xff;
 free(p);
 return v;
}

extern bool fail_battery;   /* battery_pin.c (test): the card refuses the battery file */
static void rewind_flush_failure(void)
{
 begin("game", "flow-f");
 position = 1; game_saves();
 position = 5; game_saves();
 assert(bb_rewind_start(&rw_ops, 1u << 20, 2));
 for (unsigned char v = 1; v <= 3; v++) { position = v; rw_capture(); }
 memset(ram, 7, SAVE); generation++;                 /* the game saved 7: in the core's RAM, not on the card */
 fail_battery = true;
 position = 40;
 assert(bb_rewind_step(NULL) == BB_REWIND_REFUSED && position == 40);   /* the 7 cannot reach the card: no older game over it */
 assert(card_byte() == 5);
 assert(bb_rewind_step(NULL) == BB_REWIND_REFUSED && position == 40);   /* and it stays so until a flush succeeds */
 fail_battery = false;
 assert(bb_rewind_step(NULL) == 1 && position != 40);   /* the card is back: the 7 reaches it, then the step happens */
 assert(card_byte() == 7);
 position = 1; game_saves();
 assert(pins("flow-f", 7) == 1);
 bb_rewind_stop();
 assert(bb_save_end(false));
}

static void rewind_sessions(void)
{
 /* the card has the game's save 5; the game rewinds (session one), plays on, saves 7 (not yet written), rewinds again */
 begin("game", "flow-a");
 position = 1; game_saves();
 position = 5; game_saves();
 assert(bb_rewind_start(&rw_ops, 1u << 20, 2));
 for (unsigned char v = 1; v <= 3; v++) { position = v; rw_capture(); }
 assert(bb_rewind_step(NULL) == 1);                 /* session one */
 position = 6; rw_capture();                         /* play went on: the next rewind is a new session */
 memset(ram, 7, SAVE); generation++;                 /* the game saved 7: in the core's RAM, not yet on the card */
 assert(card_byte() == 5);
 assert(bb_rewind_step(NULL) == 1);                  /* session two: the 7 must reach the card first */
 assert(card_byte() == 7);
 position = 1; game_saves();                         /* the older game writes its own view */
 assert(pins("flow-a", 7) == 1);                     /* the 7 is pinned */
 bb_rewind_stop();
 assert(bb_save_end(false));
}

/* Nothing waits for the writer: a state save while the writer sits inside the pin's SD write completes at once (the old
 * marker design drained the writer first). The alarm ends the test instead of a hang. */
static void *release_later(void *arg) { (void)arg; usleep(300000); __atomic_store_n(&release_pin, 1, __ATOMIC_RELEASE); return NULL; }
static void state_save_does_not_wait(void)
{
 begin("flowlock", "flow-lock");
 position = 1; game_saves();
 assert(bb_save_state(3, true));
 position = 5; game_saves();
 assert(bb_save_state(3, false) && position == 1);   /* an older game over the newer save: armed */
 __atomic_store_n(&stall_pin, 1, __ATOMIC_RELEASE); __atomic_store_n(&in_pin, 0, __ATOMIC_RELEASE); __atomic_store_n(&release_pin, 0, __ATOMIC_RELEASE);
 memset(ram, 2, SAVE); generation++;
 assert(bb_save_queue());                            /* the writer starts, and waits inside the pin */
 for (int i = 0; i < 5000 && !__atomic_load_n(&in_pin, __ATOMIC_ACQUIRE); i++) usleep(1000);
 assert(__atomic_load_n(&in_pin, __ATOMIC_ACQUIRE));
 alarm(10);

 assert(bb_save_state(BB_SLOT_UNDO, true));          /* completes while the writer is stalled: no drain (Undo: no postcard to archive first) */
 assert(!__atomic_load_n(&release_pin, __ATOMIC_ACQUIRE));
 alarm(0);
 pthread_t t;
 assert(!pthread_create(&t, NULL, release_later, NULL));
 assert(bb_save_flush());
 pthread_join(t, NULL);
 __atomic_store_n(&stall_pin, 0, __ATOMIC_RELEASE);
 assert(pins("flow-lock", 5) == 1);
 assert(bb_save_end(false));
}

/* A game started armed (an older state over the card's B), then saves C and quits the way gba.c does: the battery is queued
 * (the writer is inside the pin write), the Continue point is captured deferred, the session ends. The Continue's image is the
 * card's C once the writer is done, so it must not re-arm the next session: N such sessions make exactly one pin. */
static void deferred_continue_does_not_rearm(void)
{
 begin("flowc", "flow-c");
 position = 1; game_saves();
 assert(bb_save_state(3, true));
 position = 5; game_saves();
 assert(bb_save_state(3, false) && position == 1);   /* armed over the card's 5 */
 for (int cycle = 0; cycle < 5; cycle++) {
  bool first = cycle == 0;
  if (first) { __atomic_store_n(&stall_pin, 1, __ATOMIC_RELEASE); __atomic_store_n(&in_pin, 0, __ATOMIC_RELEASE); __atomic_store_n(&release_pin, 0, __ATOMIC_RELEASE); }
  memset(ram, 20 + cycle, SAVE); generation++;      /* the game's new save, this session */
  assert(bb_save_queue());
  if (first) {
   for (int i = 0; i < 5000 && !__atomic_load_n(&in_pin, __ATOMIC_ACQUIRE); i++) usleep(1000);
   assert(__atomic_load_n(&in_pin, __ATOMIC_ACQUIRE));   /* the writer is pinning the 5 */
  }
  assert(bb_save_state_end(BB_SLOT_CONTINUE, true));     /* captured while the writer is busy; published after the battery */
  pthread_t t;
  if (first)
   assert(!pthread_create(&t, NULL, release_later, NULL));   /* the writer leaves the pin write a moment after the quit began */
  assert(bb_save_flush() && bb_save_end(false));           /* the actual GBA teardown order */
  bb_save_settle();
  if (first) {
   pthread_join(t, NULL);
   __atomic_store_n(&stall_pin, 0, __ATOMIC_RELEASE);
  }
  {unsigned char img[SAVE];assert(state_image("flowc.state10", img) && !memcmp(img, ram, SAVE));}   /* the card's save, byte for byte */
  begin("flowc", "flow-c");
  assert(bb_save_state(BB_SLOT_CONTINUE, false));        /* the Continue point of the quit: the card holds its battery */
 }
 position = 77; game_saves();
 assert(pins("flow-c", 0) == 1 && pins("flow-c", 5) == 1);   /* one pin: the first session's 5 */
 assert(bb_save_end(false));
}

/* The first rewind of a session that has not overwritten its battery yet: the game's new save C is in the core's RAM only (the
 * autosave has not run). The older game the step loads carries the battery of its time, and would take C with it. */
static void rewind_first_session_protects_new_save(void)
{
 begin("game", "flow-z");
 position = 1; game_saves();
 assert(bb_save_end(false));
 begin("game", "flow-z");                             /* a new run: the card's battery is read, nothing written yet */
 assert(bb_rewind_start(&rw_ops, 1u << 20, 2));
 for (unsigned char v = 1; v <= 3; v++) { position = v; rw_capture(); }
 memset(ram, 7, SAVE); generation++;                 /* the game saves 7: in the core's RAM, not on the card */
 assert(card_byte() == 1);
 rw_battery = 1;                                     /* the older game's battery view is the 1 */
 assert(bb_rewind_step(NULL) == 1);
 rw_battery = 0;
 assert(card_byte() == 7);                           /* the 7 reached the card before the older game ran over it */
 position = 1; game_saves();                         /* the older game writes its view */
 assert(pins("flow-z", 7) == 1);
 bb_rewind_stop();
 assert(bb_save_end(false));
}

int main(int argc, char **argv)
{
 int r = pin_cases_main(argc, argv);
 assert(r == 0);
 deferred_continue_does_not_rearm();
 rewind_first_session_protects_new_save();
 rewind_sessions();
 rewind_flush_failure();
 state_save_does_not_wait();
 puts("The real rewind engine, save service, writer and pin hooks together: a second rewind session flushes the game's newer save first; a state save does not wait for a writer stalled in the pin PASS");
 return 0;
}
