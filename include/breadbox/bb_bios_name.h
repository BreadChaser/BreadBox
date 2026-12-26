#ifndef BB_BIOS_NAME_H
#define BB_BIOS_NAME_H
/* A BIOS file's own name as part of its label (a modified BIOS has no retail model name). The includer provides the
 * string functions (libc, or the boot-loaded module's own). */
#include "bb_bios.h"

/* The text fitted into a label that also holds `reserve` more characters (a space and the details after the name).
 * A name too long is cut and ends in "..", never inside a multi-byte character. */
static inline void bb_bios_fit_name(const char *text, size_t reserve, char out[BB_BIOS_NAME_LEN])
{
	const size_t room = BB_BIOS_NAME_LEN - 1 - reserve, length = strlen(text);
	if (length <= room) {
		memcpy(out, text, length + 1);
		return;
	}
	size_t keep = room - 2;
	while (keep && ((unsigned char)text[keep] & 0xC0) == 0x80) keep--;
	memcpy(out, text, keep);
	out[keep] = out[keep + 1] = '.';
	out[keep + 2] = '\0';
}
#endif
