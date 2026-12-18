#ifndef PS1_CHEAT_UNDO_H
#define PS1_CHEAT_UNDO_H
#include <stdbool.h>
#include <stdint.h>
/* What a PlayStation cheat leaves behind when it goes off. A code that writes a fixed value (80 = 16 bit, 30 = 8 bit) keeps
 * its value, and a patched instruction stays patched, because retro_cheat_reset throws the core's list away without putting
 * anything back. The bytes under each applied code are remembered when it goes on and are put back when it goes off, as long
 * as the cheat's value is still what is there (a value the game has changed since is the game's now). */
/* codes: what is on now. ram NULL: a game that is only starting (the bytes are not the game's yet); what goes on then is not put back. */
typedef struct cheat_undo cheat_undo;   /* the caller owns the pointer (NULL: nothing remembered); no static state here */
void cheat_undo_sync(cheat_undo **state, const char *const *codes, int n, uint8_t *ram, void (*invalidate)(uint32_t offset, unsigned bytes));
void cheat_undo_forget(cheat_undo **state);
/* A saved state, postcard or rewind put other RAM there: the bytes remembered are another moment's. The codes stay known (on), nothing is put back for them. */
void cheat_undo_clear_saved(cheat_undo *state);   /* the game ends or is replaced: nothing to put back */
#endif
