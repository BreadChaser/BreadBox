/* The installed title number: the version players see (Settings, About, Updates, Share, Home, the folder
 * picker, the log and the remote's status) and whether this is the release CIA (What's new). */
#include "app_version.h"
#include "app_policy.h"
#include "title_version.h"
#include "cold_code.h"
#ifndef PSX3D_COLD   /* host fixtures that stand in for cold_code.h */
#define PSX3D_COLD
#endif
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __3DS__
#include <3ds.h>
#endif

/* Until the installed number is known the build counts as a test build and shows the built-in test label:
 * a test CIA must never present itself as the release it precedes. */
#define UNKNOWN_LABEL "test build"
#define LOOKUP_TRIES 3        /* AM lookups per session; after that the answer stays unknown */
#define LOOKUP_SPACING 60     /* label draws between lookups (about a second of a screen showing it) */

/* The title number of BB_VERSION. A hotfix's fourth part counts up from its patch release (0.9.6.1 = 0.9.6 + 1,
 * tools/build/title-version.py), where test numbers also live: only this build's own number is its release. */
static PSX3D_COLD unsigned own_release(void)
{
	unsigned major = 0, minor = 0, patch = 0, hotfix = 0;
	if (sscanf(BB_VERSION, "%u.%u.%u.%u", &major, &minor, &patch, &hotfix) < 3)
		return BB_TITLE_VERSION_INVALID;
	unsigned value = bb_title_version_encode(major, minor, patch);
	return value == BB_TITLE_VERSION_INVALID ? value : value + hotfix;
}

/* 1: *value is the installed title number; 0: the lookup failed; -1: no installed title (a .3dsx). */
static PSX3D_COLD int installed_title(unsigned *value)
{
#ifdef __3DS__
	u64 self = 0;
	AM_TitleInfo info;
	int found = 0;
	if (envIsHomebrew())
		return -1;
	if (R_SUCCEEDED(APT_GetProgramID(&self)) && R_SUCCEEDED(amInit())) {
		if (R_SUCCEEDED(AM_GetTitleInfo(MEDIATYPE_SD, 1, &self, &info))) {
			*value = info.version;
			found = 1;
		}
		amExit();
	}
	return found;
#else
	/* Host tests stand in for AM: BB_TEST_TITLE_VERSION=N, "none" (a .3dsx), "fail" (every lookup fails) or
	 * "fail1:N" (the first fails, later ones find N). Unset: the release of BB_VERSION is installed. */
	static unsigned calls;
	const char *title = getenv("BB_TEST_TITLE_VERSION");
	calls++;
	if (!title) {
		*value = own_release();
		return *value == BB_TITLE_VERSION_INVALID ? -1 : 1;
	}
	if (!strcmp(title, "none"))
		return -1;
	if (!strcmp(title, "fail") || (!strncmp(title, "fail1:", 6) && calls == 1))
		return 0;
	*value = (unsigned)strtoul(strncmp(title, "fail1:", 6) ? title : title + 6, NULL, 10);
	return 1;
#endif
}

static char label[32] = UNKNOWN_LABEL;
static bool test_build = true;
static int release_state = -1;   /* 1 the release CIA, 0 a test CIA or a .3dsx, -1 not known (yet) */

/* force: a decision needs the answer now (What's new); a label redraw retries only every LOOKUP_SPACING calls. */
static PSX3D_COLD void look_up(bool force)
{
	static unsigned calls, tries;
	if (release_state >= 0 || tries >= LOOKUP_TRIES || (!force && calls++ % LOOKUP_SPACING))
		return;
	unsigned value = 0, major = 0, minor = 0, patch = 0, test = 0;
	int found = installed_title(&value);
	if (found < 0) {   /* a .3dsx: its built-in version, never the release CIA */
		snprintf(label, sizeof(label), "%s", BB_VERSION);
		test_build = false;
		release_state = 0;
	} else if (found) {
		bool known = bb_title_version_decode(value, &major, &minor, &patch, &test);
		if (known)
			bb_title_version_text(label, sizeof(label), value);
		else   /* the retired pre-0.9.0 test series: the bare number fits every place a version is shown */
			snprintf(label, sizeof(label), "%u", value);
		bool own = known && value == own_release();
		test_build = !known || (test && !own);
		release_state = own;
	} else {
		tries++;   /* the label stays the test label; What's new decides nothing */
	}
}

PSX3D_COLD const char *bb_app_version(void)
{
	look_up(false);
	return label;
}

/* Home's corner: "v0.9.5" for a version number, the fallback "test build" without the v. */
PSX3D_COLD const char *bb_app_version_tag(void)
{
	static char tag[sizeof(label) + 1];
	const char *v = bb_app_version();
	snprintf(tag, sizeof(tag), "%s%s", v[0] >= '0' && v[0] <= '9' ? "v" : "", v);
	return tag;
}

PSX3D_COLD bool bb_app_test_build(void)
{
	look_up(false);
	return test_build;
}

PSX3D_COLD int bb_app_release_state(void)
{
	look_up(true);
	return release_state;
}

PSX3D_COLD bool bb_app_release_installed(void)
{
	return bb_app_release_state() == 1;
}

BB_MENU_CODE unsigned bb_app_data_version(void)
{
	unsigned value = 0;
	if (installed_title(&value) >= 0) return value;
	value = own_release();
	return value == BB_TITLE_VERSION_INVALID ? 0 : value;
}
