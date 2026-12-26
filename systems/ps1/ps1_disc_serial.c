/* The serial of a disc whose program lies in a folder, for the game's presets, widescreen fix, controls and core rules.
 *
 * The core makes a disc's ID from the first nine letters and digits of the program SYSTEM.CNF names, folder included:
 * "TEKKEN3\SLUS_004.02" gives TEKKEN3SL, and nothing made for the game is found. The serial is the last part of the
 * path. CheckCdrom (core/libpcsxcore/misc.c) keeps its pinned code: it reports the whole path to the frontend's log just
 * before it applies the core's per-game rules, and here the ID is put right at that point.
 *
 * Saves go by the ID the disc had before, exactly as up to 0.9.6, so that this version and an older one always agree:
 * the owner of a save name (saveid.c) and the file of a "Per disc" memory card (cards.c). */
#include "ps1_disc_serial.h"
#include "app_input.h"
#include "app_log.h"
#include "cold_code.h"
#include "saveid.h"
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

BB_MENU_OBJECT_TEXT_CONST;

extern char CdromId[10];   /* core/libpcsxcore/misc.c */

/* The serial a program is named after: four letters and five digits up to its ";1", and no other letter or digit. In
 * capitals, as the core's rules have it. */
static bool serial_of(const char *name, char id[10])
{
	int n = 0;
	for (; *name && *name != ';'; name++) {
		unsigned char c = (unsigned char)*name;
		if (!isalnum(c))
			continue;
		if (n == 9 || (n < 4 ? !isalpha(c) : !isdigit(c)))
			return false;
		id[n++] = toupper(c);
	}
	id[n] = 0;
	return n == 9;
}

static void disc_program(const char *message)
{
	static const char prefix[] = "CD-ROM EXE Name: ";
	if (strncmp(message, prefix, sizeof(prefix) - 1))
		return;
	saveid_disc_id[0] = card_disc_id[0] = 0;   /* another disc */
	const char *program = message + sizeof(prefix) - 1, *name = program;
	for (const char *p = program; *p; p++)
		if (*p == '\\' || *p == '/')
			name = p + 1;
	char id[10], line[32];
	if (name == program || !serial_of(name, id) || !strcmp(id, CdromId))
		return;
	memcpy(saveid_disc_id, CdromId, sizeof(saveid_disc_id));
	/* as the core names a "Per disc" card: a dash before the first digit */
	size_t letters = strcspn(CdromId, "0123456789");
	snprintf(card_disc_id, sizeof(card_disc_id), "%.*s%s%s", (int)letters, CdromId, CdromId[letters] ? "-" : "", CdromId + letters);
	log_printf("disc: the program lies in a folder, its serial is %s, not %.9s\n", id, CdromId);
	memcpy(CdromId, id, sizeof(id));
	snprintf(line, sizeof(line), "CD-ROM ID: %s\n", id);
	input_touch_disc_log(line);   /* the preset, the touch controls and the widescreen fix, as for any disc */
}

int ps1_core_line(const char *message, const char *wanted, size_t n)
{
	disc_program(message);
	return strncmp(message, wanted, n);
}
