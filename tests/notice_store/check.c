#include <assert.h>
#include <stdlib.h>
#include "fault.h"
#include "../../app/ui/notice_bar.c"

enum { GAME_A, GAME_B };
static const char *const games[] = { "states/first", "states/second" };
static int game;
static const char *message;
static unsigned long cases, singles, doubles, cuts, faulted_cuts;
const char *bb_save_last_base(void) { return games[game]; }
const theme_t *theme(void) { static theme_t colors; return &colors; }
u32 theme_alpha(u32 color,int alpha) { return (color & 0xffffff) | ((u32)alpha << 24); }
u32 ui_bar_color(int which) { CHECK(which == UI_COL_NOTICE); return 0xffabcdef; }
void C2D_DrawRectSolid(float x,float y,float z,float w,float h,u32 color)
{ (void)x; (void)y; (void)z; (void)w; (void)h; (void)color; }
void C2D_DrawLine(float x0,float y0,u32 c0,float x1,float y1,u32 c1,float thickness,float depth)
{ (void)x0; (void)y0; (void)c0; (void)x1; (void)y1; (void)c1; (void)thickness; (void)depth; }
const char *ui_fit(const char *s,float size,float width)
{ (void)size; (void)width; return s; }
void ui_text_ex(C2D_Font font,float x,float y,float size,u32 color,u32 flags,const char *s)
{ (void)font; (void)x; (void)y; (void)size; (void)color; (void)flags; message = s; }
const char *ui_fit_body(const char *s,float size,float width)
{ (void)size; (void)width; return s; }
void ui_text_body(float x,float y,float size,u32 color,u32 flags,const char *s)
{ (void)x; (void)y; (void)size; (void)color; (void)flags; message = s; }

static uint32_t get32(const unsigned char *b)
{
 return (uint32_t)b[0] | (uint32_t)b[1]<<8 | (uint32_t)b[2]<<16 | (uint32_t)b[3]<<24;
}
static void put32(unsigned char *b,uint32_t v)
{
 for (int i = 0; i < 4; i++) b[i] = (unsigned char)(v >> (i*8));
}
static uint32_t reference_crc(const unsigned char *b)
{
 uint32_t crc = UINT32_MAX;
 for (int i = 0; i < 504; i++) {
  crc ^= b[i];
  for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ ((crc & 1) ? UINT32_C(0xedb88320) : 0);
 }
 return ~crc;
}

// Fixtures and the publication oracle use the on-disk specification directly.
static void numbered(int file,uint32_t seq,unsigned slot,unsigned flags,uint32_t retired,int owner)
{
 struct image *p = &disk[file];
 *p = (struct image){.len = 508};
 memcpy(p->bytes, "BBN1", 4);
 put32(p->bytes + 4, seq);
 put32(p->bytes + 8, retired);
 p->bytes[12] = (unsigned char)slot;
 p->bytes[13] = (unsigned char)flags;
 strcpy((char *)p->bytes + 16, games[owner]);
 put32(p->bytes + 504, reference_crc(p->bytes));
}

enum state {
 EMPTY, OLD_EMPTY, OLD_WORDING, TRUNK, ONE, TWO, TOMBSTONE, LEGACY_AND_TOMBSTONE, STAGED,
 TORN, CORRUPT, WRAP, EQUAL, CONFLICT, HALF_RANGE, STATES
};
struct latest {
 uint32_t seq, retired;
 unsigned slot, flags;
 const char *owner;
};
static struct latest latest;
static bool ambiguous;
static enum { NEVER, FAILURE, RETIRE } allowed;
static unsigned requested_slot, requested_wording;
static const char *requested_owner;

static void fixture(enum state initial)
{
 memset(disk, 0, sizeof(disk));
 for (int i = 0; i < FILES; i++) disk[i].len = -1;
 latest = (struct latest){0};
 top_file = -1;
 ambiguous = false;
 if (initial == EMPTY) return;
 if (initial == OLD_EMPTY || initial == OLD_WORDING || initial == TRUNK || initial == LEGACY_AND_TOMBSTONE) {
  disk[LEGACY] = (struct image){.len = initial == OLD_EMPTY ? 0 : initial == OLD_WORDING ? 1 : 2,
                               .bytes = {1, 5}};
  latest = (struct latest){.slot = disk[LEGACY].len == 2 ? 5 : 0, .flags = disk[LEGACY].len ? 1 : 0};
  top_file = LEGACY;
  if (initial != LEGACY_AND_TOMBSTONE) return;
 }
 numbered(A, initial == WRAP ? UINT32_MAX : 10, 3, 0, 0, GAME_A);
 top_file = A;
 latest = (struct latest){.seq = get32(disk[A].bytes + 4), .slot = 3, .owner = games[GAME_A]};
 if (initial == ONE || initial == WRAP) return;
 if (initial == LEGACY_AND_TOMBSTONE || initial == TOMBSTONE) {
  numbered(B, 11, 3, 6, 10, GAME_A);
  top_file = B;
  latest = (struct latest){.seq = 11, .retired = 10, .slot = 3, .flags = 6, .owner = games[GAME_A]};
  return;
 }
 if (initial == STAGED || initial == TORN || initial == CORRUPT) {
  int file = initial == STAGED ? STAGE : B;
  numbered(file, 11, 5, 1, 0, GAME_A);
  if (initial == CORRUPT) {
   disk[file].bytes[4] ^= 1;
   disk[file].bytes[5] ^= 1;
  } else disk[file].len = 20;
  ambiguous = file != STAGE;
  return;
 }
 if (initial == EQUAL) { disk[B] = disk[A]; return; }
 numbered(B, initial == CONFLICT ? 10 : initial == HALF_RANGE ? UINT32_C(0x8000000a) : 11,
          5, 1, 0, GAME_A);
 ambiguous = initial == CONFLICT || initial == HALF_RANGE;
 top_file = B;
 latest = (struct latest){.seq = 11, .slot = 5, .flags = 1, .owner = games[GAME_A]};
}

static void published(int file)
{
 CHECK(!ambiguous && allowed != NEVER);
 const unsigned char *b = disk[file].bytes;
 CHECK(!memcmp(b, "BBN1", 4) && get32(b + 504) == reference_crc(b));
 CHECK(get32(b + 4) == (top_file <= LEGACY ? 1 : latest.seq + 1));
 CHECK(!b[14] && !b[15] && memchr(b + 16, 0, 488));
 const char *owner = (const char *)b + 16;
 if (allowed == FAILURE) {
  CHECK(b[12] == requested_slot && !strcmp(owner, requested_owner));
  CHECK(b[13] == (requested_wording | (latest.flags & 4)));
  CHECK(get32(b + 8) == latest.retired);
 } else {
  CHECK(top_file >= 0 && !(latest.flags & 2));
  CHECK(b[12] == latest.slot && b[13] == (latest.flags | 6));
  CHECK(!strcmp(owner, latest.owner ? latest.owner : ""));
  CHECK(get32(b + 8) == latest.seq);
 }
 top_file = file;
 latest = (struct latest){.seq = get32(b + 4), .retired = get32(b + 8),
                          .slot = b[12], .flags = b[13],
                          .owner = *owner ? (!strcmp(owner,games[GAME_A]) ? games[GAME_A] : games[GAME_B]) : NULL};
}

static void observe(bool unknown)
{
 message = NULL;
 bool live = top_file >= 0 && !(latest.flags & 2);
 CHECK(ui_postcard_failure_draw() == (unknown || live));
 if (unknown) {
  CHECK(message && !strcmp(message, UI_PC_CHECK_SD));
  CHECK(!postcard_failure_kept.source);
 } else if (live) {
  const char *expected = latest.flags & 1 ? UI_PC_SAVE_FAILED : ui_term(UI_TERM_SAVE_FAILED);
  CHECK(message && !strcmp(message, expected));
  CHECK(postcard_failure_kept.slot == latest.slot);
 } else CHECK(!message);
}

static void restore(void)
{
 allowed = NEVER;
 ui_postcard_failure_restore();
 bool unknown = ambiguous || !listing;
 for (int i = LEGACY; i < STAGE; i++)
  if (disk[i].len >= 0 && !read_ok[i]) unknown = true;
 observe(unknown);
}

static void fail_save(int owner,unsigned slot,unsigned wording)
{
 game = owner;
 allowed = FAILURE;
 requested_slot = slot;
 requested_wording = wording;
 requested_owner = games[owner];
 ui_postcard_failure(slot - 1, false, wording != 0);
}

static void saved(int owner,unsigned slot)
{
 game = owner;
 allowed = RETIRE;
 int count = publishes;
 bool matching = latest.owner && !strcmp(latest.owner, games[owner]) && !(latest.flags & 2) && latest.slot == slot;
 ui_postcard_saved(slot - 1);
 if (!matching) CHECK(count == publishes);
}

static void expire(void)
{
 allowed = RETIRE;
 for (int i = 0; i < 200; i++) ui_postcard_failure_draw();
 ui_postcard_failure_sync(false);
}

enum action { BOOT, FAIL_A3, FAIL_A5, FAIL_B5, SAVE_A3, SAVE_A5, SAVE_B5, FADE, MENU, CLOSE, ACTIONS };
static void action(enum action op)
{
 switch (op) {
 case BOOT: restore(); break;
 case FAIL_A3: fail_save(GAME_A, 3, 0); break;
 case FAIL_A5: fail_save(GAME_A, 5, 1); break;
 case FAIL_B5: fail_save(GAME_B, 5, 0); break;
 case SAVE_A3: saved(GAME_A, 3); break;
 case SAVE_A5: saved(GAME_A, 5); break;
 case SAVE_B5: saved(GAME_B, 5); break;
 case FADE: expire(); break;
 case MENU:
  allowed = postcard_failure_waiting && postcard_failure_frames ? FAILURE : RETIRE;
  seconds += 3;
  ui_postcard_failure_sync(false);
  break;
 case CLOSE:
  allowed = postcard_failure_waiting && postcard_failure_frames ? FAILURE : RETIRE;
  ui_postcard_failure_sync(true);
  break;
 default: CHECK(false);
 }
}

static void reset_faults(void)
{
 step = inject = second = cut = hits = file_opens = dir_opens = publishes = removals = 0;
 sticky_op = sticky_files = sticky_left = 0;
 seconds = 100;
 short_write = 16;
}

static void closing_failure(void)
{
 reset_faults();
 fixture(EMPTY);
 game = GAME_A;
 allowed = FAILURE;
 requested_slot = 3;
 requested_wording = 0;
 requested_owner = games[GAME_A];
 ui_postcard_failure(2, true, false);
 CHECK(!file_opens && !dir_opens && !publishes);
 ui_postcard_failure_sync(true);
 CHECK(publishes == 1);
}

static int row(enum state state, enum action a, enum action b,int at,int faults,int power)
{
 snprintf(context, sizeof(context), "start %d, operations %d/%d, fault %d+%d, cut %d",
          state, a, b, at, faults, power);
 reset_faults();
 fixture(state);
 inject = at;
 second = faults == 2 ? at + 1 : 0;
 cut = power;
 if (!setjmp(cut_jump)) {
  restore();
  action(a);
  action(b);
 }
 int reached = step;
 if (!faults && !power) cases++;
 if (!power && faults == 1 && hits == 1) singles++;
 if (!power && faults == 2 && hits == 2) doubles++;
 if (power && reached == power) {
  if (!faults) cuts++;
  else if (hits == faults) faulted_cuts++;
 }
 inject = second = cut = 0;
 restore();
 return reached;
}

static void table(void)
{
 for (enum state s = EMPTY; s < STATES; s++)
  for (enum action a = BOOT; a < ACTIONS; a++)
   for (enum action b = BOOT; b < ACTIONS; b++) {
    int steps = row(s, a, b, 0, 0, 0);
    for (int i = 1; i <= steps; i++) {
     row(s, a, b, i, 0, i);
     for (int faults = 1; faults <= 2; faults++) {
      int fault_steps = row(s, a, b, i, faults, 0);
      for (int power = i + faults - 1; power <= fault_steps; power++)
       row(s, a, b, i, faults, power);
     }
    }
   }
}

static void named(const char *name,enum state s)
{
 snprintf(context, sizeof(context), "%s", name);
 reset_faults();
 fixture(s);
 restore();
}

static void regressions(void)
{
 named("round 1: older notice returns after failed rewrite", TWO);
 sticky_files = 1 << STAGE; sticky_op = VERIFY; sticky_left = 1;
 fail_save(GAME_A, 7, 0);
 CHECK(top_file == B && latest.slot == 5 && publishes == 0);
 restore();

 named("round 1: same-slot rewrite failure loses retirement", TWO);
 sticky_files = 1 << STAGE; sticky_op = WRITE_OPEN; sticky_left = 1;
 fail_save(GAME_A, 5, 1);
 saved(GAME_A, 5);
 restore();
 CHECK(latest.flags & 2);

 named("round 2: settle deletes unreadable newest alongside older", TWO);
 sticky_files = (1 << B) | (1 << STAGE); sticky_op = READ_OPEN; sticky_left = -1;
 fail_save(GAME_A, 7, 0);
 CHECK(!publishes && !removals && disk[B].len == 508);
 restore();
 CHECK(message && !strcmp(message, UI_PC_CHECK_SD));

 named("round 2: settle deletes sole unreadable newest", ONE);
 sticky_files = 1 << A; sticky_op = FETCH; sticky_left = -1;
 fail_save(GAME_A, 7, 0);
 restore();
 CHECK(!publishes && !removals && message && !strcmp(message, UI_PC_CHECK_SD));

 named("round 2: transient startup read rolls back specific warning", TWO);
 sticky_files = 1 << B; sticky_op = READ_OPEN; sticky_left = 2;
 restore();
 CHECK(!publishes && !removals && postcard_failure_kept.slot == 5);

 named("round 2: failed unlink resurrects dismissed notice", TWO);
 sticky_files = 1 << B; sticky_op = UNLINK; sticky_left = 1;
 saved(GAME_A, 5);
 CHECK(latest.flags & 2);
 restore();
 seconds += 3;
 action(MENU);
 CHECK(disk[B].len < 0);
 restore();

 named("round 3: acting on a stale slot erases newer notice", TWO);
 sticky_files = 1 << B; sticky_op = FETCH; sticky_left = -1;
 restore();
 CHECK(message && !strcmp(message, UI_PC_CHECK_SD));
 sticky_left = 0;
 saved(GAME_A, 3);
 CHECK(!publishes && !removals);
 restore();
 CHECK(postcard_failure_kept.slot == 5);

 named("round 3: unreadable dismissal resurrects legacy notice", TRUNK);
 sticky_files = 1 << LEGACY; sticky_op = UNLINK; sticky_left = 1;
 expire();
 CHECK((latest.flags & 2) && disk[LEGACY].len == 2);
 sticky_files = 1 << top_file; sticky_op = READ_OPEN; sticky_left = -1;
 restore();
 CHECK(message && !strcmp(message, UI_PC_CHECK_SD));
 sticky_left = 0;
 restore();
 action(MENU);
 CHECK(disk[LEGACY].len < 0);
 restore();

 named("round 3: cleanup rescan failure retains the retry", LEGACY_AND_TOMBSTONE);
 sticky_files = 1 << LEGACY; sticky_op = READ_CLOSE; sticky_left = -1;
 action(MENU);
 CHECK(disk[LEGACY].len == 2 && !removals);
 sticky_left = 0;
 action(MENU);
 CHECK(disk[LEGACY].len < 0);
 restore();

 named("an unreadable stage cannot be overwritten", STAGED);
 sticky_files = 1 << STAGE; sticky_op = READ_OPEN; sticky_left = -1;
 fail_save(GAME_A, 5, 1);
 CHECK(disk[STAGE].len == 20 && !publishes && !removals);
 restore();

 named("round 3: both numbered records unreadable", TWO);
 sticky_files = (1 << A) | (1 << B); sticky_op = FETCH; sticky_left = -1;
 restore();
 CHECK(message && !strcmp(message, UI_PC_CHECK_SD));
 fail_save(GAME_A, 7, 0);
 CHECK(!publishes && !removals);

 named("round 3: stuck retirement does no frame-by-frame I/O", TWO);
 sticky_files = 1 << STAGE; sticky_op = WRITE_OPEN; sticky_left = -1;
 expire();
 int opens = file_opens + dir_opens;
 for (int i = 0; i < 60; i++) ui_postcard_failure_sync(false);
 CHECK(file_opens + dir_opens == opens);

 named("a waiting replacement wins over a failed retirement", TWO);
 sticky_files = 1 << STAGE; sticky_op = WRITE_OPEN; sticky_left = 2;
 expire();
 fail_save(GAME_B, 7, 0);
 CHECK(!publishes);
 action(MENU);
 CHECK(publishes == 1 && latest.slot == 7 && !(latest.flags & 2));

 for (int owner = GAME_A; owner <= GAME_B; owner++) {
  named("same-slot success rechecks its game after a failed scan", TWO);
  sticky_files = 1 << STAGE; sticky_op = WRITE_OPEN; sticky_left = 1;
  fail_save(owner, 5, 1);
  sticky_files = 1 << B; sticky_op = READ_OPEN; sticky_left = 3;
  saved(owner, 5);
  CHECK(!publishes && !removals);
  action(MENU);
  CHECK((publishes == 1) == (owner == GAME_A));
  CHECK(!!(latest.flags & 2) == (owner == GAME_A));
 }

 named("publication wraps through zero", WRAP);
 fail_save(GAME_A, 5, 1);
 CHECK(latest.seq == 0 && latest.slot == 5);
 restore();

 named("matching slot across games does not dismiss", TWO);
 saved(GAME_B, 5);
 CHECK(!publishes && latest.slot == 5);
 saved(GAME_A, 5);
 CHECK(publishes == 1 && (latest.flags & 2));
 restore();

 named("checked before saving, then an external newer notice arrives", ONE);
 numbered(B, 11, 5, 1, 0, GAME_A);
 top_file = B;
 latest = (struct latest){.seq = 11, .slot = 5, .flags = 1, .owner = games[GAME_A]};
 saved(GAME_A, 3);
 CHECK(!publishes && !removals);
 restore();

 // The tagged 0.9.4 source has no notice reader or writer. Its upgrade
 // footprint is the empty fixture. Earlier markers and trunk are fixed inputs.
 named("0.9.4 and historical one- and two-byte markers", EMPTY);
 for (enum state s = OLD_EMPTY; s <= TRUNK; s++) {
  reset_faults();
  fixture(s);
  restore();
  struct image old = disk[LEGACY];
  saved(GAME_B, 5);
  CHECK(!publishes && !memcmp(&old, &disk[LEGACY], sizeof(old)));
  fail_save(GAME_A, 5, 1);
  CHECK(!memcmp(&old, &disk[LEGACY], sizeof(old)));
  expire();
  CHECK(disk[LEGACY].len < 0 && (latest.flags & 2));
  restore();
 }

 named("highest generation read during a failed replacement survives in RAM", ONE);
 numbered(B, 11, 5, 1, 0, GAME_A);
 top_file = B;
 latest = (struct latest){.seq = 11, .slot = 5, .flags = 1, .owner = games[GAME_A]};
 sticky_files = 1 << STAGE; sticky_op = WRITE_OPEN; sticky_left = 1;
 fail_save(GAME_A, 7, 0);
 CHECK(!publishes);
 // The card temporarily loses the newest directory entry. Even a
 // successful listing can no longer authorize a write based on slot 3.
 struct image newest = disk[B];
 disk[B].len = -1;
 saved(GAME_A, 3);
 fail_save(GAME_A, 7, 0);
 CHECK(!publishes && !removals);
 disk[B] = newest;
 restore();

 for (int length = 0; length < 508; length += length ? 249 : 8) {
  named("partial stage with a valid-looking header never publishes", TWO);
  short_write = length;
  sticky_files = 1 << STAGE; sticky_op = WRITE; sticky_left = 1;
  fail_save(GAME_A, 7, 0);
  CHECK(disk[STAGE].len == length && !publishes && !removals);
  restore();
 }
}

static void costs(void)
{
 const enum state fixtures[] = {EMPTY, TRUNK, ONE, TWO, TOMBSTONE};
 for (unsigned i = 0; i < sizeof(fixtures) / sizeof(*fixtures); i++) {
  named("open budget at startup and Pause", fixtures[i]);
  CHECK(dir_opens == 1 && file_opens <= 2 && !publishes && !removals);
  printf("Startup fixture %d: %d directory + %d file opens\n", fixtures[i], dir_opens, file_opens);
  int opens = dir_opens + file_opens;
  ui_postcard_failure_sync(false);
  saved(GAME_A, 9);
  CHECK(dir_opens + file_opens == opens);
 }
 named("Pause failure on a clean SD card", EMPTY);
 file_opens = dir_opens = 0;
 fail_save(GAME_A, 3, 0);
 CHECK(file_opens == 1 && dir_opens == 1);
 printf("Idle Pause: 0 opens. First failed Pause write: %d directory + %d file opens.\n", dir_opens, file_opens);
}

int main(void)
{
 closing_failure();
 regressions();
 costs();
 table();
 printf("Notice table: %lu healthy, %lu single faults, %lu consecutive pairs, %lu clean cuts, %lu cuts after faults.\n",
        cases, singles, doubles, cuts, faulted_cuts);
 return 0;
}
