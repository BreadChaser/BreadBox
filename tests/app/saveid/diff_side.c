// One side of the save-name differential test (differential.c): trunk's saveid.c or this branch's, compiled under
// a prefix (SIDE) so both link into one binary. Every record family it opens for reading is noted (diff_note_read),
// and so is every memory card it opens.
#include <dirent.h>
#include <stdio.h>
#define CAT_(a, b) a##b
#define CAT(a, b) CAT_(a, b)
#define saveid_begin CAT(SIDE, _saveid_begin)
#define saveid_confirm CAT(SIDE, _saveid_confirm)
#define saveid_preflight CAT(SIDE, _saveid_preflight)
#define ps1_settings_identity CAT(SIDE, _ps1_settings_identity)
#define saveid_unrecorded CAT(SIDE, _saveid_unrecorded)
#define saveid_provisional CAT(SIDE, _saveid_provisional)
#define saveid_unreadable CAT(SIDE, _saveid_unreadable)
#define saveid_refusal_title CAT(SIDE, _saveid_refusal_title)
#define saveid_refusal_text CAT(SIDE, _saveid_refusal_text)
FILE *diff_fopen(const char *path, const char *mode);
DIR *diff_opendir(const char *path);
#define fopen diff_fopen
#define opendir diff_opendir
#include SIDE_SOURCE
