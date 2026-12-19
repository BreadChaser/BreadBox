static void test_part_cheats(const bb_resident_exports *exp)
{
 bb_cheatdb_raw cdb;
 uint8_t rec_key[4] = {0};
 assert(exp->cheatdb->open(&cdb, "assets/romfs/cheats/gba.bbc"));
 assert(exp->cheatdb->record(&cdb, 0u, rec_key));
 exp->cheatdb->close(&cdb);

 mock_cht_len = 0; mock_cht_exists = false; mock_cht_resets = mock_cht_sets = 0;
 bb_cheats_raw ch = {0};
 exp->cheats->open_with(&ch, "gba", "testgame", mock_cht_reset, mock_cht_set,
                        "assets/romfs/cheats/gba.bbc", rec_key, 16u, exp->codebreaker->valid);
 exp->cheats->enter(&ch);
 unsigned bundled_n = exp->cheats->count(&ch);
 assert(bundled_n > 0u);
 assert(exp->cheats->add(&ch, "Max HP", "82025840 0044"));
 assert(exp->cheats->count(&ch) == bundled_n + 1u);
 /* Distinguish same-signature label() vs note() on user row 0 and bundled row 1 */
 assert(strcmp(exp->cheats->label(&ch, 0u), "Max HP") == 0);
 assert(strcmp(exp->cheats->note(&ch, 0u), "Cheat") == 0);
 assert(strcmp(exp->cheats->note(&ch, 1u), "CodeBreaker") == 0);
 assert(!exp->cheats->enabled(&ch, 0u));
 assert(exp->cheats->toggle(&ch, 0u));
 assert(exp->cheats->enabled(&ch, 0u));
 assert(exp->cheats->nth_on(&ch, 0u) == 0);
 assert(mock_cht_sets >= 1u);
 exp->cheats->apply(&ch);
 exp->cheats->force_off(&ch, 0u);
 assert(!exp->cheats->enabled(&ch, 0u));
 assert(!exp->cheats->add(&ch, "Bad Seed", "92025840 0044"));
 assert(strstr(exp->cheats->refusal(&ch), "cannot run that code") != NULL);
 /* The SNES file view reads and edits only the raw user rows, through its own resident state. */
 bb_cheats_raw file = {0}; size_t code_size = 0; bool file_enabled = true;
 assert(exp->cheats->file_open(&file, "gba", "testgame"));
 assert(exp->cheats->file_rows(&file) == 1);
 const char *raw_code = exp->cheats->file_code(&file, 0u, &code_size, &file_enabled);
 assert(raw_code && code_size == strlen("82025840 0044") && file_enabled);
 assert(memcmp(raw_code, "82025840 0044", code_size) == 0);
 assert(exp->cheats->file_enable(&file, 0u, false));
 raw_code = exp->cheats->file_code(&file, 0u, &code_size, &file_enabled);
 assert(raw_code && !file_enabled && code_size == strlen("82025840 0044") && memcmp(raw_code, "82025840 0044", code_size) == 0);
 exp->cheats->close(&file);
 exp->cheats->leave(&ch);
 exp->cheats->close(&ch);

 /* Exercise open() (no validator) and open_checked() (no bundled DB) */
 mock_cht_len = 0; mock_cht_exists = false; mock_cht_resets = mock_cht_sets = 0;
 bb_cheats_raw ch_open = {0};
 exp->cheats->open(&ch_open, "ps1", "open_game", mock_cht_reset, mock_cht_set, NULL, NULL, 16u);
 exp->cheats->enter(&ch_open);
 assert(exp->cheats->add(&ch_open, "Plain", "80000100 0001"));
 exp->cheats->leave(&ch_open);
 exp->cheats->close(&ch_open);

 mock_cht_len = 0; mock_cht_exists = false; mock_cht_resets = mock_cht_sets = 0;
 bb_cheats_raw ch_chk = {0};
 exp->cheats->open_checked(&ch_chk, "gba", "chk_game", mock_cht_reset, mock_cht_set, exp->codebreaker->valid);
 exp->cheats->enter(&ch_chk);
 assert(!exp->cheats->add(&ch_chk, "Bad", "92025840 0044"));
 exp->cheats->leave(&ch_chk);
 exp->cheats->close(&ch_chk);
#if BB_PROGRESS_PATHS
 bb_cheats_raw ch_slot = {0};
 exp->cheats->open_game(&ch_slot, BBP_GAME("gba", "slot_game"), mock_cht_reset, mock_cht_set,
                        NULL, NULL, 16u, exp->codebreaker->valid);
 assert(ch_slot.path != NULL);
 exp->cheats->open_slot(&ch_slot, NULL, mock_cht_reset, mock_cht_set,
                        NULL, NULL, 16u, exp->codebreaker->valid);
 assert(ch_slot.path == NULL);
 exp->cheats->close(&ch_slot);
#endif
#ifdef BB_CHEAT_EXTENDED_KEY
 const uint8_t cart_key[16]={0};
 exp->cheats->open_attached(&ch,BBP_GAME("nes","testgame"),mock_cht_reset,mock_cht_set,
                            "assets/romfs/cheats/nes.bbc",cart_key,20u,NULL);
 assert(ch.has_extended_key && ch.db_extended_key==cart_key);
 exp->cheats->close(&ch);
#endif
}
