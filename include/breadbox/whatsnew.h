#pragma once
#include <stdbool.h>

#define BB_SEEN_VERSION_CAP 64
extern char config_seen_version[BB_SEEN_VERSION_CAP];
bool bb_whatsnew_changed(bool had_data, const char *seen, const char *version, bool has_highlights);
void bb_whatsnew_boot(bool had_config);
bool bb_whatsnew_due(void);
bool bb_whatsnew_take(void);   /* after the card has been presented */
void bb_whatsnew_defer(void);   /* not this run: the card stays due for the next start */
bool bb_whatsnew_waiting(void);   /* the card is due and there is something to show (home.c holds the room's input until it has) */
void bb_whatsnew_seen_boot(bool had_data);   /* whatsnew_seen.c */
bool bb_whatsnew_seen_take(bool presented);
void bb_whatsnew_seen_defer(void);   /* whatsnew_seen.c */
const char *bb_whatsnew_title(void);   /* "Coming in 0.9.5" on a test build, else "What's new in 0.9.5" */
char *bb_whatsnew_read_asset(void);
void bb_whatsnew_prepare(void);
void bb_whatsnew_exit(void);
void bb_whatsnew_open(void);
const char *bb_whatsnew_label(void);
void bb_whatsnew_room(int screen, bool ready, void (*present)(void (*)(void *)));
