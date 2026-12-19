#ifndef BB_APP_VERSION_H
#define BB_APP_VERSION_H
#include <stdbool.h>
/* From the installed title number (tools/build/title-version.py). The version players see: "0.9.5" for a
 * release, "0.9.4.18" for test build 18 after 0.9.4, BB_VERSION for a .3dsx, and "test build" while the
 * lookup fails (a few retries), never a release label. */
const char *bb_app_version(void);
const char *bb_app_version_tag(void);   /* Home: "v0.9.5", or "test build" (no "v") while the lookup fails */
/* True for a test build (four-part version, or unknown): its What's new names the coming release. */
bool bb_app_test_build(void);
/* 1 when the installed title number is BB_VERSION's release number, 0 for a test CIA or a .3dsx, -1 while
 * the lookup fails (a few tries per session, then it stays unknown). */
int bb_app_release_state(void);
bool bb_app_release_installed(void);
unsigned bb_app_data_version(void); /* CIA title number or the .3dsx build version (0 on lookup failure) */
#endif
