typedef bb_cheatdb bb_cheatdb_raw;

struct bb_cheatlist;
typedef bool (*bb_cheatlist_visit_fn)(void *user, unsigned row, uint64_t hash, const char *desc, const char *code, char type);

/* Typed sub-table for bundled cheat database reader (modules/resident/bb_cheatdb.c). */
typedef struct {
 uint64_t (*hash)(const char *code);
 bool (*open)(bb_cheatdb_raw *db, const char *path);
 void (*set_packs)(unsigned current, unsigned previous);
 bool (*open_next)(bb_cheatdb_raw *db, const char *builtin_path, unsigned *next);
 bool (*open_list)(bb_cheatdb_raw *db, const char *builtin_path);
 void (*close)(bb_cheatdb_raw *db);
 bool (*record)(bb_cheatdb_raw *db, uint32_t i, uint8_t *key);
 bool (*entries)(bb_cheatdb_raw *db, uint32_t i, uint32_t *entries);
 int (*find_checked)(bb_cheatdb_raw *db, const uint8_t key[4], uint32_t *record);
 bool (*find)(bb_cheatdb_raw *db, const uint8_t key[4], uint32_t *record);
 struct bb_cheatlist *(*list_open)(bb_cheatdb_raw *db, const uint32_t *records, unsigned n,
                                   const uint64_t *hide, unsigned nhide, bool index);
 void (*list_close)(struct bb_cheatlist *list);
 unsigned (*list_count)(const struct bb_cheatlist *list);
 const char *(*list_row)(struct bb_cheatlist *list, unsigned i, char *type);
 char *(*list_code)(struct bb_cheatlist *list, unsigned i, char **desc);
 bool (*list_each)(struct bb_cheatlist *list, bb_cheatlist_visit_fn visit, void *user);
 const char *(*type_note)(char type);
 const char *(*fold)(const char *name, const char *prev);
 enum bb_cheatdb_check (*verify)(const char *, const char *, unsigned, bb_cheatdb_cursor *, bool (*)(void));
} bb_cheatdb_api;
