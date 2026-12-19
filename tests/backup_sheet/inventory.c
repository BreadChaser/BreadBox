/* Scan real history files through the overlay inventory and both storage readers. */
#include <assert.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include "backup_sheet.h"
#include "bb_paths.h"
#include "bb_point_reader.h"
#include "statefile_disk.h"
#include "../common/test_tmpdir.h"

enum { SAVE_BYTES = 128 * 1024, STATE_BYTES = 32 };
static const time_t base = 1797136904;
static const char *const systems[] = {"ps1", "gba", "gb", "nes"};
static const unsigned char owner[BB_STATE_OWNER_BYTES] = {1};
static char active_group[80];
static const char *cart_magic;
static time_t clock_now = 1797400000;

time_t __wrap_time(time_t *result)
{
 if (result) *result = clock_now;
 return clock_now;
}

static unsigned char ram[SAVE_BYTES];
char Mcd1Data[SAVE_BYTES], Mcd2Data[SAVE_BYTES];
bool clip_replay_session;

void *retro_get_memory_data(unsigned id) { (void)id; return ram; }
size_t retro_get_memory_size(unsigned id) { (void)id; return sizeof ram; }
uint64_t osGetTime(void) { return 1000; }
void log_printf(const char *fmt, ...) { (void)fmt; }
void emu_osd(const char *message) { (void)message; }
void emu_osd_alert(const char *message) { (void)message; }
void __real_LoadMcd(int port, char *path) { (void)port; (void)path; }


static void write_parts(const char *path, const void *first, size_t first_size,
 const void *second, size_t second_size, const void *third, size_t third_size)
{
 FILE *file = fopen(path, "wb");
 assert(file);
 assert(fwrite(first, 1, first_size, file) == first_size);
 if (second_size) assert(fwrite(second, 1, second_size, file) == second_size);
 if (third_size) assert(fwrite(third, 1, third_size, file) == third_size);
 assert(!fclose(file));
}

static void put(const char *path, const void *bytes, size_t size)
{
 write_parts(path, bytes, size, NULL, 0, NULL, 0);
}

static void group_dir(const char *group)
{
 char path[128];
 assert(snprintf(path, sizeof path, "Backups/%s", group) < (int)sizeof path);
 assert(!mkdir(path, 0700));
}

static void entry_path(char *path, size_t size, const char *group, unsigned seq,
 hist_kind_t kind, time_t date, const char *ext)
{
 assert(snprintf(path, size, "Backups/%s/%08u-%s-%ld%s",
    group, seq, history_kind_name(kind), (long)date, ext) < (int)size);
}

static void state(const char *path, bool ps1, bool foreign, bool damaged)
{
 unsigned char payload[STATE_BYTES] = {9, 8, 7};
 if (ps1) {
  memcpy(payload, foreign ? "WRONG GAME" : "STv4 PCSX", 9);
  state_trailer_t trailer = {.version = 1,
   .data_len = STATE_BYTES, .flags = STATE_SEALED};
  memcpy(trailer.magic, "PSX3Dsv1", sizeof trailer.magic);
  uint32_t crc = crc32(0, payload, sizeof payload);
  trailer.crc = crc32(crc, (const unsigned char *)&trailer, offsetof(state_trailer_t, crc));
  write_parts(path, payload, sizeof payload, &trailer,
   damaged ? sizeof trailer / 2 : sizeof trailer, NULL, 0);
 } else {
  bb_state_header header = {.version = 2, .bytes = STATE_BYTES,
   .crc = crc32(0, payload, sizeof payload)};
  memcpy(header.magic, cart_magic, sizeof header.magic);
  unsigned char other[BB_STATE_OWNER_BYTES] = {2};
  write_parts(path, &header, sizeof header, payload,
   damaged ? sizeof payload / 2 : sizeof payload, foreign ? other : owner, sizeof owner);
 }
}

static bool cart_header(const void *p)
{
 const bb_state_header *header = p;
 return !memcmp(header->magic, cart_magic, sizeof header->magic) && header->version == 2;
}

static bb_point_stamp no_stamp(const char *path, bool previous)
{
 (void)path; (void)previous;
 return (bb_point_stamp){0};
}

static bool cart_probe(hist_entry_t *row, bool previous, bool verify)
{
 (void)verify;
 const bb_point_reader reader = {cart_magic, owner, cart_header, no_stamp, true};
 return history_probe_cart(row, previous, &reader);
}

static bool ps1_header(const void *p) { return !memcmp(p, "STv4 PCSX", 9); }

static bool ps1_probe(hist_entry_t *row, bool previous, bool verify)
{
 (void)previous;
 FILE *file = fopen(row->path, "rb");
 if (!file) return false;
 struct stat st;
 state_trailer_t trailer;
 const safe_format_t fmt = {.size = STATE_BYTES + sizeof trailer, .valid = ps1_header};
 bool good = !fstat(fileno(file), &st) &&
    ps1_state_read_sealed(file, st.st_size, &fmt, verify, &trailer);
 assert(!fclose(file));
 return good;
}

static const backup_reader reader = {history_older, history_game_saves, cards_list, free};

static void expect_row(const backup_inventory *inventory, int index, hist_kind_t kind,
 time_t date, const char *expected)
{
 const hist_entry_t *entry = backup_row(inventory, index);
 assert(entry && entry->kind == kind && entry->when == date);
 assert(!strcmp(entry->path, expected));
}

static void seed_points(const backup_request *request, const char *ext)
{
 char path[160];
 entry_path(path, sizeof path, request->group, 1, HIST_TIMER, base, ext);
 state(path, request->ps1, false, false);
 for (unsigned i = 2; i <= 11; i++) {
  entry_path(path, sizeof path, request->group, i, HIST_LOAD, base + i, ext);
  state(path, request->ps1, false, false);
 }
 for (unsigned i = 12; i <= 20; i++) {
  entry_path(path, sizeof path, request->group, i, HIST_TIMER, base + i, ext);
  state(path, request->ps1, false, false);
 }
 entry_path(path, sizeof path, request->group, 21, HIST_TIMER, base + 21, ext);
 state(path, request->ps1, true, false);
 entry_path(path, sizeof path, request->group, 22, HIST_TIMER, base + 22, ext);
 state(path, request->ps1, false, true);
 const char *const excluded[] = {"another-slot", "another-game"};
 for (size_t i = 0; i < sizeof excluded / sizeof *excluded; i++) {
  group_dir(excluded[i]);
  entry_path(path, sizeof path, excluded[i], 23, HIST_TIMER, base + 23, ext);
  state(path, request->ps1, false, false);
  entry_path(path, sizeof path, excluded[i], 24, HIST_CARD_PIN, base + 24,
    request->ps1 ? ".srm" : ".sav");
  put(path, ram, sizeof ram);
 }
}

static void seed_game_saves(const backup_request *request, const char *ext)
{
 char path[160];
 const hist_kind_t kinds[] = {HIST_CARD_SESSION, HIST_CARD_DAY, HIST_CARD_PIN};
 const size_t prefixes[] = {0, 64, 3904};
 const unsigned char header[3904] = {0};
 for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++) {
  entry_path(path, sizeof path, request->group, 23 + (unsigned)i, kinds[i], base + 40 + i, ext);
  size_t prefix = request->ps1 ? prefixes[i] : 0;
  write_parts(path, header, prefix, ram, request->battery_bytes, NULL, 0);
 }
 /* An empty newest copy and a truncated copy inside the valid sequence
  * must never hide the usable records behind them. */
 entry_path(path, sizeof path, request->group, 26, HIST_CARD_PIN, base + 43, ext);
 put(path, ram, 0);
 entry_path(path, sizeof path, request->group, 24, HIST_CARD_PIN, base + 41, ext);
 put(path, ram, 512);
}

static void same_inventory(unsigned system)
{
 const char *name = systems[system];
 assert(!mkdir(name, 0700) && !chdir(name));
 assert(!mkdir("Backups", 0700));
 assert(snprintf(active_group, sizeof active_group, "%s-playthrough-1", name) < (int)sizeof active_group);
 group_dir(active_group);
 history_set_root("Backups");
 cart_magic = system == 1 ? "BBGBAST1" : "BBSTATE1";
 bool ps1 = system == 0;
 const char *ext = ps1 ? ".sta" : ".state10";
 const char *game_ext = ps1 ? ".srm" : ".sav";
 if (ps1) {
  /* A properly formatted empty memory card is the selected game's live Save RAM. */
  ram[0] = 'M'; ram[1] = 'C'; ram[127] = 'M' ^ 'C';
  for (unsigned block = 1; block <= 15; block++)
   ram[block * 128] = ram[block * 128 + 127] = 0xa0;
  char card_path[100];
  assert(snprintf(card_path, sizeof card_path, "%s%s", active_group, game_ext) < (int)sizeof card_path);
  put(card_path, ram, sizeof ram);
  cards_begin(card_path);
 }
 backup_request request = {.group = active_group, .current = "live", .ps1 = ps1,
    .probe = ps1 ? ps1_probe : cart_probe, .battery_bytes = system >= 2 ? 8192 : SAVE_BYTES};
 backup_inventory inventory;
 backup_scan(&inventory, &request, &reader);
 assert(inventory.status == CARD_LIST_READY && !inventory.points && !inventory.copies);
 assert(!backup_row(&inventory, -1) && !backup_row(&inventory, 0));
 backup_release(&inventory, &reader);

 char path[160];
 entry_path(path, sizeof path, active_group, 1, HIST_TIMER, base, ext);
 state(path, ps1, false, false);
 backup_scan(&inventory, &request, &reader);
 assert(inventory.points == 1 && !inventory.copies);
 expect_row(&inventory, 0, HIST_TIMER, base, path);
 assert(!backup_row(&inventory, 1));
 backup_release(&inventory, &reader);

 seed_points(&request, ext);
 seed_game_saves(&request, game_ext);
 backup_scan(&inventory, &request, &reader);
 assert(inventory.status == CARD_LIST_READY && inventory.points == BACKUP_STATES && inventory.copies == 3);
 for (int row = 0; row < inventory.points; row++) {
  int seq = 20 - row;
  hist_kind_t kind = seq >= 12 || seq == 1 ? HIST_TIMER : HIST_LOAD;
  time_t date = base + (seq == 1 ? 0 : seq);
  entry_path(path, sizeof path, active_group, (unsigned)seq, kind, date, ext);
  expect_row(&inventory, row, kind, date, path);
  assert(!strcmp(history_ring_tag(kind), kind == HIST_TIMER ? "While playing" : "Before load"));
  char age[40];
  clock_now = date + 120;
  history_age_text(age, sizeof age, (uint32_t)date);
  assert(!strcmp(age, "2 min ago"));
 }
 const hist_kind_t kinds[] = {HIST_CARD_PIN, HIST_CARD_DAY, HIST_CARD_SESSION};
 for (int i = 0; i < inventory.copies; i++) {
  entry_path(path, sizeof path, active_group, 25 - (unsigned)i, kinds[i], base + 42 - i, game_ext);
  expect_row(&inventory, inventory.points + i, kinds[i], base + 42 - i, path);
  if (ps1) assert(cards_copy_saves(&inventory.game.cards[i]) == 0);
 }
 assert(!backup_row(&inventory, inventory.points + inventory.copies));
 backup_release(&inventory, &reader);
 if (ps1) {
  cards_end();
 } else {
  request.battery_bytes = 0;
  backup_scan(&inventory, &request, &reader);
  assert(inventory.points == BACKUP_STATES && !inventory.copies);
  assert(!backup_row(&inventory, inventory.points));
  backup_release(&inventory, &reader);
 }
 assert(!chdir(".."));
 printf("%s inventory: empty, single, two groups, both full state rings and isolation PASS\n", name);
}

static void migrated_ring(void)
{
 static const char group[] = "gba-9C47756C823A29D1942DEEA7000080004242474241435243464C455443483634-1";
 static const time_t dates[] = {
  1797136904, 1797136913, 1797218973, 1797218982, 1797218991,
  1797273767, 1797273845, 1797273857, 1797327637, 1797327653
 };
 static const char moved[] = "Saves/Backups";
 assert(!mkdir("migration", 0700) && !chdir("migration"));
 assert(!mkdir("Saves", 0700) && !mkdir(moved, 0700));
 char path[180];
 assert(snprintf(path, sizeof path, "%s/%s", moved, group) < (int)sizeof path);
 assert(!mkdir(path, 0700));
 assert(!chdir("Saves"));
 char paths[HIST_RING][180];
 for (unsigned i = 0; i < HIST_RING; i++) {
  entry_path(paths[i], sizeof paths[i], group, 8 + i, HIST_SAVE, dates[i], ".sav");
  memset(ram, 8 + i, sizeof ram);
  put(paths[i], ram, sizeof ram);
 }
 history_set_root("Backups");
 backup_request request = {.group = group, .current = "live", .probe = cart_probe, .battery_bytes = SAVE_BYTES};
 backup_inventory inventory;
 backup_scan(&inventory, &request, &reader);
 assert(!inventory.points && inventory.copies == HIST_RING);
 for (unsigned i = 0; i < HIST_RING; i++) {
  unsigned source = HIST_RING - 1 - i;
  expect_row(&inventory, (int)i, HIST_SAVE, dates[source], paths[source]);
  const hist_entry_t *entry = backup_row(&inventory, (int)i);
  assert(entry->size == SAVE_BYTES && entry->seq == 8 + source);
  assert(!strcmp(history_ring_tag(entry->kind), "Before save"));
  FILE *file = fopen(entry->path, "rb");
  assert(file && fgetc(file) == (int)entry->seq && !fclose(file));
 }
 char age[40];
 clock_now = dates[HIST_RING - 1] + 86400;
 history_age_text(age, sizeof age, (uint32_t)backup_row(&inventory, 0)->when);
 assert(!strcmp(age, "Dec 15  09:40"));
 assert(!backup_row(&inventory, HIST_RING));
 backup_release(&inventory, &reader);
 assert(!chdir("../.."));
 puts("GBA migrated slot 1: ten 128 KiB saves, original date, label, sequence and data PASS");
}

int main(void)
{
 char scratch[512];
 assert(test_mkdtemp(scratch, sizeof scratch, "backup-inventory") && !chdir(scratch));
 for (unsigned i = 0; i < sizeof systems / sizeof *systems; i++) same_inventory(i);
 migrated_ring();
}
