#pragma once
#include <stdbool.h>

bool ps1_pause_save(void *card, void (*present)(void *, const char *), void (*refresh)(void *));
