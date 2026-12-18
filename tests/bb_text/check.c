/* The description table parser (app/ui/bb_text.c) on a file with the awkward lines a hand-edited table can have. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bb_text.h"
int main(void)
{
	assert(bb_text_open());
	/* a key with no text names nothing: the caller's fallback stands */
	assert(!bb_text_value("k.general", "on"));
	assert(bb_text("k.general") && !strcmp(bb_text("k.general"), "General text."));
	assert(!bb_text("k.empty"));
	assert(bb_text_value("k.value", "Fast on") && !strcmp(bb_text_value("k.value", "Fast on"), "The fast one."));
	/* the cost entries of a value; a costless value and a missing key */
	const char *words = NULL;
	assert(bb_text_cost("k.value", "Fast on", true, &words) == 1 && words && !strcmp(words, "Slightly slower."));
	assert(bb_text_cost("k.value", "Fast on", false, &words) == 0);
	assert(bb_text_cost_any("k.value", true) && !bb_text_cost_any("k.value", false) && !bb_text_cost_any("k.general", true));
	/* no key, an empty key, no cursor: nothing, and no crash */
	int cursor = 0;
	assert(!bb_text_cost_any(NULL, true) && !bb_text_cost_any("", true));
	assert(!bb_text_each(NULL, &cursor) && !bb_text_each("", &cursor) && !bb_text_each("k.value", NULL));
	/* every value line of a key, once each (cost entries are not lines) */
	int lines = 0;
	for (cursor = 0; bb_text_each("k.value", &cursor);) lines++;
	assert(lines == 1);
	bb_text_close();
	puts("PASS: the description table skips keys with no text and survives null and empty keys");
	return 0;
}
