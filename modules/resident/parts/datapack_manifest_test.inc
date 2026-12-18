static void test_part_datapack_manifest(const bb_resident_exports *exp)
{
 const char manifest[] = "{\"format\":1,\"pack\":7,\"date\":\"2026-12-05\","
                         "\"app_min\":1,\"builtin\":true,\"sections\":[]}";
 dp_manifest parsed;
 assert(exp->datapack_manifest->parse(manifest, sizeof(manifest) - 1, &parsed));
 assert(parsed.pack == 7 && parsed.builtin && parsed.count == 0);
 assert(!exp->datapack_manifest->parse(manifest, sizeof(manifest), &parsed));
 dp_section settings = {.name = "game-settings"};
 assert(exp->datapack_manifest->kind(&settings) == DP_SETTINGS);
}
