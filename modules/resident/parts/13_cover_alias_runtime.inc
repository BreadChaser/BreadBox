extern const char *mod_cover_alias_lookup(bb_cover_alias_system, const char *);
static const bb_cover_alias_api cover_alias_api = { .lookup = mod_cover_alias_lookup };
