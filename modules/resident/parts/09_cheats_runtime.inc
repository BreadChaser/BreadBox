extern void mod_bb_cheats_open_with(bb_cheats_raw *c, const char *sys, const char *key,
                                    void (*reset)(void), void (*set)(unsigned, bool, const char *),
                                    const char *db_path, const uint8_t *db_key, unsigned max_active,
                                    bool (*valid)(const char *));
extern void mod_bb_cheats_open(bb_cheats_raw *c, const char *sys, const char *key,
                               void (*reset)(void), void (*set)(unsigned, bool, const char *),
                               const char *db_path, const uint8_t *db_key, unsigned max_active);
extern void mod_bb_cheats_open_checked(bb_cheats_raw *c, const char *sys, const char *key,
                                       void (*reset)(void), void (*set)(unsigned, bool, const char *),
                                       bool (*valid)(const char *));
extern void mod_bb_cheats_close(bb_cheats_raw *c);
extern void mod_bb_cheats_enter(bb_cheats_raw *c);
extern void mod_bb_cheats_leave(bb_cheats_raw *c);
extern unsigned mod_bb_cheats_count(const bb_cheats_raw *c);
extern const char *mod_bb_cheats_label(bb_cheats_raw *c, unsigned i);
extern bool mod_bb_cheats_enabled(const bb_cheats_raw *c, unsigned i);
extern int mod_bb_cheats_nth_on(const bb_cheats_raw *c, unsigned n);
extern bool mod_bb_cheats_toggle(bb_cheats_raw *c, unsigned i);
extern void mod_bb_cheats_force_off(bb_cheats_raw *c, unsigned i);
extern bool mod_bb_cheats_add(bb_cheats_raw *c, const char *name, const char *code);
extern void mod_bb_cheats_apply(bb_cheats_raw *c);
extern const char *mod_bb_cheats_refusal(const bb_cheats_raw *c);
extern const char *mod_bb_cheats_note(bb_cheats_raw *c, unsigned i);
extern bool mod_bb_cheat_file_open(bb_cheats_raw *c,const char *system,const char *key);
extern int mod_bb_cheat_file_rows(bb_cheats_raw *c);
extern const char *mod_bb_cheat_file_code(bb_cheats_raw *c,unsigned row,size_t *size,bool *enabled);
extern bool mod_bb_cheat_file_enable(bb_cheats_raw *c,unsigned row,bool enabled);

#if BB_PROGRESS_PATHS
extern __typeof__(bb_cheats_open_game) mod_bb_cheats_open_game;
extern __typeof__(bb_cheats_open_slot) mod_bb_cheats_open_slot;
#endif
#ifdef BB_CHEAT_EXTENDED_KEY
extern __typeof__(bb_cheats_open_attached) mod_bb_cheats_open_attached;
#endif
static const bb_cheats_api cheats_api = {
#ifdef BB_CHEAT_EXTENDED_KEY
 .open_attached = mod_bb_cheats_open_attached,
#endif
 .open_with = mod_bb_cheats_open_with,
 .open = mod_bb_cheats_open,
 .open_checked = mod_bb_cheats_open_checked,
 .close = mod_bb_cheats_close,
 .enter = mod_bb_cheats_enter,
 .leave = mod_bb_cheats_leave,
 .count = mod_bb_cheats_count,
 .label = mod_bb_cheats_label,
 .enabled = mod_bb_cheats_enabled,
 .nth_on = mod_bb_cheats_nth_on,
 .toggle = mod_bb_cheats_toggle,
 .force_off = mod_bb_cheats_force_off,
 .add = mod_bb_cheats_add,
 .apply = mod_bb_cheats_apply,
 .refusal = mod_bb_cheats_refusal,
 .note = mod_bb_cheats_note,
#if BB_PROGRESS_PATHS
 .open_game = mod_bb_cheats_open_game,
 .open_slot = mod_bb_cheats_open_slot,
#endif
 .file_open=mod_bb_cheat_file_open,
 .file_rows=mod_bb_cheat_file_rows,
 .file_code=mod_bb_cheat_file_code,
 .file_enable=mod_bb_cheat_file_enable,
};
