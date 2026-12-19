static void test_part_cheat_undo(const bb_resident_exports *exp)
{
 assert(exp->cheat_undo && exp->cheat_undo->sync && exp->cheat_undo->forget && exp->cheat_undo->clear_saved);
 uint8_t *fake_ram = calloc(1, 0x200000);
 assert(fake_ram != NULL);
 fake_ram[0x100] = 0x12; fake_ram[0x101] = 0x34;
 struct cheat_undo *cu_st = NULL;
 const char *c_on[] = { "80000100 5678" };
 exp->cheat_undo->sync(&cu_st, c_on, 1, fake_ram, NULL);
 fake_ram[0x100] = 0x78; fake_ram[0x101] = 0x56;
 exp->cheat_undo->sync(&cu_st, NULL, 0, fake_ram, NULL);
 assert(fake_ram[0x100] == 0x12 && fake_ram[0x101] == 0x34);

 exp->cheat_undo->sync(&cu_st, c_on, 1, fake_ram, NULL);
 fake_ram[0x100] = 0x78; fake_ram[0x101] = 0x56;
 exp->cheat_undo->clear_saved(cu_st);
 exp->cheat_undo->sync(&cu_st, NULL, 0, fake_ram, NULL);
 assert(fake_ram[0x100] == 0x78 && fake_ram[0x101] == 0x56);

 exp->cheat_undo->forget(&cu_st);
 assert(cu_st == NULL);
 free(fake_ram);
}
