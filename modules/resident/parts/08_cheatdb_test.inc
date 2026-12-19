static bool mock_cdb_visit(void *user, unsigned row, uint64_t hash, const char *desc, const char *code, char type)
{
 (void)row;
 assert(hash != 0u && desc && *desc && code && *code && type != 0);
 (*(unsigned *)user)++;
 return false; /* stop after first visited row */
}

static void test_part_cheatdb(const bb_resident_exports *exp)
{
 assert(exp->cheatdb && exp->cheatdb->open && exp->cheatdb->list_open);
 mock_fopen_pack_path = "assets/romfs/cheats/gba.bbc";
 exp->cheatdb->set_packs(2u, 0u);
 bb_cheatdb_cursor cursor = {0};
 assert(exp->cheatdb->verify("assets/romfs/cheats/gba.bbc", "c", 5u, &cursor, NULL) == BB_CHEATDB_DAMAGE);

 bb_cheatdb_raw cdb_next;
 unsigned next = 0u;
 assert(exp->cheatdb->open_next(&cdb_next, "assets/romfs/cheats/gba.bbc", &next) && cdb_next.source == 0u);
 exp->cheatdb->close(&cdb_next);
 assert(exp->cheatdb->open_next(&cdb_next, "assets/romfs/cheats/gba.bbc", &next) && cdb_next.source == 2u);
 exp->cheatdb->close(&cdb_next);

 bb_cheatdb_raw cdb_list;
 assert(exp->cheatdb->open_list(&cdb_list, "assets/romfs/cheats/gba.bbc") && cdb_list.source == 0u);
 exp->cheatdb->close(&cdb_list);

 bb_cheatdb_raw cdb;
 assert(exp->cheatdb->open(&cdb, "assets/romfs/cheats/gba.bbc") && cdb.source == 2u);
 mock_fopen_pack_path = NULL;
 exp->cheatdb->set_packs(0u, 0u);
 assert(cdb.count > 100u && cdb.key_len == 4u);
 uint8_t rec_key[4] = {0};
 assert(exp->cheatdb->record(&cdb, 0u, rec_key));
 uint32_t entry_count = 0u;
 assert(exp->cheatdb->entries(&cdb, 0u, &entry_count) && entry_count > 0u);

 uint32_t found = 999999u;
 assert(exp->cheatdb->find_checked(&cdb, rec_key, &found) == 1 && found == 0u);
 uint32_t found2 = 999999u;
 assert(exp->cheatdb->find(&cdb, rec_key, &found2) && found2 == 0u);

 uint32_t rec0 = 0u;
 struct bb_cheatlist *cl = exp->cheatdb->list_open(&cdb, &rec0, 1u, NULL, 0u, true);
 assert(cl != NULL && exp->cheatdb->list_count(cl) == entry_count);
 char ctype = 0;
 const char *r0 = exp->cheatdb->list_row(cl, 0u, &ctype);
 assert(r0 && *r0 && ctype == 'c');
 assert(strcmp(exp->cheatdb->type_note(ctype), "CodeBreaker") == 0);
 char *rdesc = NULL;
 char *rcode = exp->cheatdb->list_code(cl, 0u, &rdesc);
 assert(rcode && *rcode && rdesc && strcmp(rdesc, r0) == 0);
 assert(exp->cheatdb->hash(rcode) != 0u);
 free(rcode); free(rdesc);

 unsigned visited = 0u;
 assert(exp->cheatdb->list_each(cl, mock_cdb_visit, &visited) && visited == 1u);
 assert(strcmp(exp->cheatdb->fold("Infinite Health P2", "Infinite Health P1"), "Infinite Health P2") == 0);
 assert(strcmp(exp->cheatdb->fold("Alpha Beta Gamma Delta Two", "Alpha Beta Gamma Delta One"), "Gamma Delta Two") == 0);
 exp->cheatdb->list_close(cl);
}
