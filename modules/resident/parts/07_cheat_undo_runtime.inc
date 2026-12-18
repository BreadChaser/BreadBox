extern void mod_cheat_undo_sync(struct cheat_undo **state, const char *const *codes, int n, uint8_t *ram,
                                void (*invalidate)(uint32_t, unsigned));
extern void mod_cheat_undo_forget(struct cheat_undo **state);
extern void mod_cheat_undo_clear_saved(struct cheat_undo *state);

static const bb_cheat_undo_api cheat_undo_api = {
 .sync = mod_cheat_undo_sync,
 .forget = mod_cheat_undo_forget,
 .clear_saved = mod_cheat_undo_clear_saved,
};
