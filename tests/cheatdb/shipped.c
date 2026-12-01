/* The lists that ship in assets/romfs/cheats must open with the reader the app uses, and list their games. */
#include <assert.h>
#include <stdio.h>
#include "bb_cheatdb.h"

static bool count(void *user, unsigned row, uint64_t hash, const char *desc, const char *code, char type)
{
 (void)row; (void)hash; (void)desc; (void)code; (void)type;
 ++*(unsigned *)user;
 return true;
}

int main(int argc, char **argv)
{
 assert(argc == 4);
 for (int f = 1; f < argc; ++f) {
  bb_cheatdb db;
  assert(bb_cheatdb_open(&db, argv[f]) && db.count > 100);
  unsigned total = 0;
  for (uint32_t r = 0; r < db.count; ++r) {
   uint32_t n = 0;
   assert(bb_cheatdb_entries(&db, r, &n) && n > 0);
   total += n;
  }
  uint32_t record = db.count / 2;
  bb_cheatlist *list = bb_cheatlist_open(&db, &record, 1, NULL, 0, false);
  assert(list);
  unsigned seen = 0;
  assert(bb_cheatlist_each(list, count, &seen) && seen > 0);
  bb_cheatlist_close(list);
  printf("shipped %s: %u games, %u entries\n", argv[f], db.count, total);
 }
 return 0;
}
