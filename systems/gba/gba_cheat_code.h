#ifndef GBA_CHEAT_CODE_H
#define GBA_CHEAT_CODE_H
#include <stdbool.h>
/* A CodeBreaker code gpSP can run exactly as written (the packer's gba_code_ok in tools/cheats/pack.py has the same rules and
 * tests/cheatdb/gba_code_vectors.txt the same vectors): "AAAAAAAA VVVV" words, at most 64, no encryption seed (9...), a slide
 * (4...) and a super code (5...) with all the words they read, button checks only as D0000020 with one button, and
 * addresses in memory a game can have (not 0, 1 or F). Anything else is refused before it can show On. */
bool gba_cheat_code_valid(const char *code);
#endif
