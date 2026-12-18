struct bb_cheats_view;
typedef bb_cheats bb_cheats_raw;

/* Typed sub-table for per-game cheat list/parser/editor (modules/resident/bb_cheats.c). */
typedef struct {
 void (*open_with)(bb_cheats_raw *c, const char *sys, const char *key, void (*reset)(void), void (*set)(unsigned, bool, const char *),
                   const char *db_path, const uint8_t *db_key, unsigned max_active, bool (*valid)(const char *));
 void (*open)(bb_cheats_raw *c, const char *sys, const char *key, void (*reset)(void), void (*set)(unsigned, bool, const char *),
              const char *db_path, const uint8_t *db_key, unsigned max_active);
 void (*open_checked)(bb_cheats_raw *c, const char *sys, const char *key, void (*reset)(void), void (*set)(unsigned, bool, const char *),
                      bool (*valid)(const char *));
 void (*close)(bb_cheats_raw *c);
 void (*enter)(bb_cheats_raw *c);
 void (*leave)(bb_cheats_raw *c);
 unsigned (*count)(const bb_cheats_raw *c);
 const char *(*label)(bb_cheats_raw *c, unsigned i);
 bool (*enabled)(const bb_cheats_raw *c, unsigned i);
 int (*nth_on)(const bb_cheats_raw *c, unsigned n);
 bool (*toggle)(bb_cheats_raw *c, unsigned i);
 void (*force_off)(bb_cheats_raw *c, unsigned i);
 bool (*add)(bb_cheats_raw *c, const char *name, const char *code);
 void (*apply)(bb_cheats_raw *c);
 const char *(*refusal)(const bb_cheats_raw *c);
 const char *(*note)(bb_cheats_raw *c, unsigned i);
#if BB_PROGRESS_PATHS
 __typeof__(bb_cheats_open_game) *open_game;
 __typeof__(bb_cheats_open_slot) *open_slot;
#endif
#ifdef BB_CHEAT_EXTENDED_KEY
 __typeof__(bb_cheats_open_attached) *open_attached;
#endif
 bool (*file_open)(bb_cheats_raw *c,const char *system,const char *key);
 int (*file_rows)(bb_cheats_raw *c);
 const char *(*file_code)(bb_cheats_raw *c,unsigned row,size_t *size,bool *enabled);
 bool (*file_enable)(bb_cheats_raw *c,unsigned row,bool enabled);
} bb_cheats_api;
