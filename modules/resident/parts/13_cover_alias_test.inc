static void test_part_cover_alias(const bb_resident_exports *exp)
{
 const char *alias = exp->cover_alias->lookup(BB_COVER_ALIAS_GB, "Aerostar (Japan) (En)");
 assert(alias && !strcmp(alias, "Aerostar (Japan)"));
 assert(!exp->cover_alias->lookup(BB_COVER_ALIAS_GBC, "Aerostar (Japan) (En)"));
}
