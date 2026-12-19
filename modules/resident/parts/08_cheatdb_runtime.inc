extern uint64_t mod_bb_cheat_hash(const char *code);
extern bool mod_bb_cheatdb_open(bb_cheatdb_raw *db, const char *path);
extern void mod_bb_cheatdb_set_packs(unsigned current, unsigned previous);
extern bool mod_bb_cheatdb_open_next(bb_cheatdb_raw *db, const char *builtin_path, unsigned *next);
extern bool mod_bb_cheatdb_open_list(bb_cheatdb_raw *db, const char *builtin_path);
extern void mod_bb_cheatdb_close(bb_cheatdb_raw *db);
extern bool mod_bb_cheatdb_record(bb_cheatdb_raw *db, uint32_t i, uint8_t *key);
extern bool mod_bb_cheatdb_entries(bb_cheatdb_raw *db, uint32_t i, uint32_t *entries);
extern int mod_bb_cheatdb_find_checked(bb_cheatdb_raw *db, const uint8_t key[4], uint32_t *record);
extern bool mod_bb_cheatdb_find(bb_cheatdb_raw *db, const uint8_t key[4], uint32_t *record);
extern struct bb_cheatlist *mod_bb_cheatlist_open(bb_cheatdb_raw *db, const uint32_t *records, unsigned n,
                                                  const uint64_t *hide, unsigned nhide, bool index);
extern void mod_bb_cheatlist_close(struct bb_cheatlist *list);
extern unsigned mod_bb_cheatlist_count(const struct bb_cheatlist *list);
extern const char *mod_bb_cheatlist_row(struct bb_cheatlist *list, unsigned i, char *type);
extern char *mod_bb_cheatlist_code(struct bb_cheatlist *list, unsigned i, char **desc);
extern bool mod_bb_cheatlist_each(struct bb_cheatlist *list, bb_cheatlist_visit_fn visit, void *user);
extern const char *mod_bb_cheatdb_type_note(char type);
extern const char *mod_bb_cheat_fold(const char *name, const char *prev);

extern __typeof__(bb_cheatdb_verify) mod_bb_cheatdb_verify;
static const bb_cheatdb_api cheatdb_api = {
 .hash = mod_bb_cheat_hash,
 .open = mod_bb_cheatdb_open,
 .set_packs = mod_bb_cheatdb_set_packs,
 .open_next = mod_bb_cheatdb_open_next,
 .open_list = mod_bb_cheatdb_open_list,
 .close = mod_bb_cheatdb_close,
 .record = mod_bb_cheatdb_record,
 .entries = mod_bb_cheatdb_entries,
 .find_checked = mod_bb_cheatdb_find_checked,
 .find = mod_bb_cheatdb_find,
 .list_open = mod_bb_cheatlist_open,
 .list_close = mod_bb_cheatlist_close,
 .list_count = mod_bb_cheatlist_count,
 .list_row = mod_bb_cheatlist_row,
 .list_code = mod_bb_cheatlist_code,
 .list_each = mod_bb_cheatlist_each,
 .type_note = mod_bb_cheatdb_type_note,
 .fold = mod_bb_cheat_fold,
 .verify = mod_bb_cheatdb_verify,
};
