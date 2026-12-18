/* config.c's side of Customize > Font / Icons (config_customize.c). */
#pragma once
#include <stdbool.h>
#include <stdio.h>
#include "customize_ids.h"

bool config_customize_parse(const char *key, const char *value);   /* true: the key is ours */
void config_customize_write(FILE *f);
void config_customize_clear(void);                                  /* both Theme, no save */
void config_customize_keep(char font[BB_CUSTOMIZE_ID_MAX], char icon[BB_CUSTOMIZE_ID_MAX]);
void config_customize_restore(const char font[BB_CUSTOMIZE_ID_MAX], const char icon[BB_CUSTOMIZE_ID_MAX]);
bool config_customize_key(const char *key);                         /* the PlayStation reset keeps it */
