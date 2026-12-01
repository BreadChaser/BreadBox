/* The Continue point's picture warning on the Pause card: a postcard that got its picture neither clears it nor
 * lets its own "Saved" line replace it; a postcard that lost its own picture shows the warning. */
#include <assert.h>
#include <stdio.h>
#include "pause_warning.h"

const char bb_notice_no_picture[] = "Saved without a picture.";   /* bb_save.c on the 3DS */
int main(void)
{
 uint64_t now = 100;
 assert(bb_pause_warning_up(BB_NOTICE_NO_PICTURE, now, now + 3));
 assert(!bb_pause_warning_up(BB_NOTICE_NO_PICTURE, now, now));          /* expired */
 assert(!bb_pause_warning_up("Saved on postcard 3", now, now + 3));     /* another line */
 assert(bb_pause_warning_stays(true, "Saved on postcard 3"));          /* up before: the "Saved" line does not replace it */
 assert(!bb_pause_warning_stays(false, "Saved on postcard 3"));        /* none before: the "Saved" line is cleared as always */
 assert(bb_pause_warning_stays(false, BB_NOTICE_NO_PICTURE));          /* this postcard lost its own picture */
 puts("pause card picture warning PASS");
 return 0;
}
