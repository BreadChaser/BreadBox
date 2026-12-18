static void test_part_ps1_bios_files(const bb_resident_exports *exp)
{
 const bb_ps1_bios_files_api *api = exp->ps1_bios_files;
 assert(api && api->classify && api->image_size && api->preference);
 assert(!exp->ps1_bios_files->classify(NULL, 0, NULL, 0, 0, NULL));
 assert(exp->ps1_bios_files->image_size("scph5501.bin", 512u * 1024u) == 512u * 1024u);
 assert(exp->ps1_bios_files->image_size("unirom.bin", 512u * 1024u) == 0);
 assert(exp->ps1_bios_files->preference("SCPH5501.BIN") == 1);
}
