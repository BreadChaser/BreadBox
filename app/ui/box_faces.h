#ifndef BB_BOX_FACES_H
#define BB_BOX_FACES_H
#include <stdbool.h>
#include <stddef.h>

enum box_face { BOX_FRONT, BOX_SPINE, BOX_BACK };
enum { BOX_SCAN_ART = 254 };
/* Cover worker only. Empty or missing selections follow Automatic.
 * With no preference, discover a scan beside the game or under covers/. */
bool box_face_save(const char *game, enum box_face face, const char *picture);
bool box_face_choice(const char *game, enum box_face face, char *picture, size_t cap);
bool box_face_find(const char *game, enum box_face face, char *picture, size_t cap);
#endif
