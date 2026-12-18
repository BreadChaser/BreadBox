/* Typed sub-table for menu/pause cheat undo tracker (modules/resident/cheat_undo.c). */
struct cheat_undo;
typedef struct {
 void (*sync)(struct cheat_undo **state, const char *const *codes, int n, uint8_t *ram,
              void (*invalidate)(uint32_t offset, unsigned bytes));
 void (*forget)(struct cheat_undo **state);
 void (*clear_saved)(struct cheat_undo *state);
} bb_cheat_undo_api;
