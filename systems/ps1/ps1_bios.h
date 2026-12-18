#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "bb_bios.h"
/* The PlayStation's BIOS choice at launch (ps1_bios.c). */
void ps1_bios_launch_scope(bool entering); /* prepare firmware only for the launch settings read */
int ps1_bios_choice(bool game);          /* the stored choice in a scope (bb_bios.h values) */
const char *ps1_bios_continue_note(void);
const char *ps1_bios_row_value(bool game);   /* the Settings row: the choice's name */
void ps1_bios_change(bool game, int direction);   /* the next or previous choice, stored */
bool ps1_bios_overridden(void);   /* the open game has its own choice */
void ps1_bios_store(bool game, int value);   /* store it there (a game's own, or the system's) */
