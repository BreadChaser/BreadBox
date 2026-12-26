#pragma once
#include <stddef.h>

/* strncmp for a line of the core. The line with the disc's program also puts the ID of a disc right whose program lies
 * in a folder. In strncmp's place, so that measured code behind the caller does not move. */
int ps1_core_line(const char *message, const char *wanted, size_t n);
/* "TEKKEN-3SL": the name such a disc's "Per disc" memory card keeps, else "" (cards.c) */
extern char card_disc_id[12];
