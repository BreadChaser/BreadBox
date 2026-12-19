/* A first Play's folder, made by the save worker after the game has started. GPL-2.0-or-later. */
#ifndef BB_FIRST_FOLDER_H
#define BB_FIRST_FOLDER_H
#include <stdbool.h>
#include <stddef.h>
#include "bb_progress_owner.h"

typedef struct bbp_first_folder bbp_first_folder;

/* The launch publisher's fast case. Only the route calls a launch publisher, and only for an owner it found with no
 * folder and no earlier progress anywhere (bbp_route_locked: OWNER_ABSENT with every old layout CLEAR, under the game's
 * lease); anything it could not read refused the launch or chose the old layout first. Such a game has nothing to
 * protect, so it can start before its folder exists. This copies the request, names the folder (the same name
 * bbp_publish_game_folder gives a free first candidate) into out and returns the job for the save worker. NULL: not
 * this case (a name already taken, a request this copy does not cover, no memory): publish and wait as before. */
bbp_first_folder *bbp_first_folder_prepare(char *out, size_t cap, const bbp_folder_owner *owner);
/* A prepared job that will not be queued after all (the caller then publishes and waits). */
void bbp_first_folder_discard(bbp_first_folder *job);
/* The save worker's job: makes the folder exactly where the game was told, then frees the job. */
void bbp_first_folder_run(void *job);
/* A write into the folder a first Play was told about waits here until the save worker has made it, or failed to
 * (safefile's write calls: the battery writer, the Quit's Continue point and every other writer go through them). */
void bbp_first_folder_gate(const char *path);
/* Folder jobs queued and not finished: no save job may run before them (bb_later.c). */
unsigned bbp_first_folder_pending(void);
/* The last finished job: 1 made, -1 failed (the session's saves fail where the folder is missing), 0 none yet. */
int bbp_first_folder_last(void);

#endif
