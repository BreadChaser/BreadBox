/* The picker and its tests use the same text, including rounded sizes. */
#ifndef BB_IMPORT_DETAILS_H
#define BB_IMPORT_DETAILS_H
#include "ui_words.h"
static inline void import_details(int (*format)(char *, size_t, const char *, ...),
                                  char out[64], unsigned bytes, const char *date, unsigned number)
{
	char size[24];
	if (bytes < 1024) format(size, sizeof size, "%u bytes", bytes);
	else if (bytes < 1024 * 1024) format(size, sizeof size, "%u KB", bytes / 1024);
	else {
		unsigned tenths = ((uint64_t)bytes * 10 + 524288) >> 20;
		format(size, sizeof size, "%u.%u MB", tenths / 10, tenths % 10);
	}
	int n = number ? format(out, 64, "#%u ", number) : 0;
	format(out + n, 64 - n, UI_IMPORT_DETAILS, size, date);
}
#endif
