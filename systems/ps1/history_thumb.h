#pragma once
#include "history.h"
#include "safefile.h"
#include <stdio.h>
#include <string.h>

#define TW 256          // thumbnail size, 4:3
#define TH 192
#define THM_MAGIC 0x48543350   // "P3TH"

typedef struct {
	uint32_t magic;
	uint16_t w, h;
	uint32_t saved;          // seconds since 1970, 3DS clock
} thm_hdr_t;

static bool thm_head_ok(const void *head)
{
	thm_hdr_t h;
	memcpy(&h, head, sizeof(h));
	return h.magic == THM_MAGIC && h.w == TW && h.h == TH;
}

/* Archived pictures have the state's stamp. A pending Continue backup
 * names its picture .thm.bak rather than .bak.thm. */
static bool ps1_history_picture(const hist_entry_t *entry, uint16_t *pixels)
{
 char path[SAFE_PATH_CAP];
 int n = strlen(entry->path);
 bool backup = n > 4 && !strcmp(entry->path+n-4, ".bak");
 if (snprintf(path, sizeof path, "%.*s.thm%s", backup ? n-4 : n, entry->path,
              backup ? ".bak" : "") >= (int)sizeof path) return false;
 FILE *file = fopen(path, "rb");
 if (!file) return false;
 thm_hdr_t h;
 bool ok = fread(&h, sizeof h, 1, file) == 1 && thm_head_ok(&h) && h.saved == entry->when &&
           fread(pixels, sizeof *pixels, TW*TH, file) == TW*TH && fgetc(file) == EOF && !ferror(file);
 return !fclose(file) && ok;
}
