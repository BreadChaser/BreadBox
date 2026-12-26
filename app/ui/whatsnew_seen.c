/* Which What's new notice this start shows and what it marks as seen (whatsnew.c calls in). */
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "cold_code.h"
#include "whatsnew.h"
#include "whatsnew_text.h"
#include "app_policy.h"
#include "app_version.h"
#include "bb_save.h"

/* The seen value keeps two halves, "<release>|<build>": the release CIA reads and writes only the first, a
 * test CIA or a .3dsx built from the same version only the second (its build), so neither marks the other's
 * notice as seen. While the installed number is unknown (a failed lookup) nothing is decided or written:
 * the decision waits for the next due check or presentation. */
static bool pending, had_data, undecided, deferred;
/* The seen value is written behind the menu (a write that waited here took seconds on a slow card while the library
 * scan ran): once the writer has ended, a write that failed puts the value back, so the notice comes again. */
static bool confirming BB_LATE_BSS;
static char confirm_before[BB_SEEN_VERSION_CAP] BB_LATE_BSS;
#ifdef BB_HOME_IMAGE_BUILD
void bb_whatsnew_state_save(bool *p_pending, bool *p_had, bool *p_undecided, bool *p_deferred,
                            bool *p_confirming, char p_before[BB_SEEN_VERSION_CAP])
{
 *p_pending = pending;
 *p_had = had_data;
 *p_undecided = undecided;
 *p_deferred = deferred;
 *p_confirming = confirming;
 memcpy(p_before, confirm_before, BB_SEEN_VERSION_CAP);
}
void bb_whatsnew_state_restore(bool p_pending, bool p_had, bool p_undecided, bool p_deferred,
                               bool p_confirming, const char p_before[BB_SEEN_VERSION_CAP])
{
 pending = p_pending;
 had_data = p_had;
 undecided = p_undecided;
 deferred = p_deferred;
 confirming = p_confirming;
 memcpy(confirm_before, p_before, BB_SEEN_VERSION_CAP);
}
#endif
static BB_MENU_CODE void confirm(void)   /* menu gaps: the late cold window is full */
{
 if(!confirming || !bb_save_settle_timeout(0))return;
 confirming=false;
 if(!config_last_save_ok())memcpy(config_seen_version,confirm_before,sizeof(confirm_before));
}
static PSX3D_COLD void seen_half(char out[BB_SEEN_VERSION_CAP], bool release)
{
 const char *bar=strchr(config_seen_version,'|');
 if(release)snprintf(out,BB_SEEN_VERSION_CAP,"%.*s",bar?(int)(bar-config_seen_version):BB_SEEN_VERSION_CAP,config_seen_version);
 else snprintf(out,BB_SEEN_VERSION_CAP,"%s",bar?bar+1:"");
}
static PSX3D_COLD void decide(bool shown)
{
 int state=bb_app_release_state();
 undecided=state<0;
 if(undecided){pending=false;return;}
 bool release=state>0;
 const char *key=release?BB_CHANGELOG_VERSION:BB_BUILD;
 char seen[BB_SEEN_VERSION_CAP],other[BB_SEEN_VERSION_CAP];
 seen_half(seen,release);seen_half(other,!release);
 pending=bb_whatsnew_changed(had_data,seen,key,BB_CHANGELOG_HAS_HIGHLIGHTS);
 if(pending && !shown)return;
 if(!strcmp(seen,key))return;
 memcpy(confirm_before,config_seen_version,sizeof(confirm_before));
 char next[2*BB_SEEN_VERSION_CAP+2];
 if(release)snprintf(next,sizeof(next),other[0]?"%s|%s":"%s",key,other);
 else snprintf(next,sizeof(next),"%s|%s",other,key);
 if(strlen(next)>=sizeof(config_seen_version))   /* never cut a half: keep this build's own */
  snprintf(next,sizeof(next),release?"%s":"|%s",key);
 snprintf(config_seen_version,sizeof(config_seen_version),"%.*s",(int)sizeof(config_seen_version)-1,next);
 confirming=true;
 config_save();
}
PSX3D_COLD void bb_whatsnew_seen_boot(bool had)
{
 had_data=had;
 decide(false);
}

PSX3D_COLD void bb_whatsnew_seen_defer(void){deferred=true;}   /* the automatic card is cancelled for this run; the seen value is untouched */
PSX3D_COLD bool bb_whatsnew_seen_take(bool presented)
{
 confirm();
 if(undecided)decide(false);
 bool due=pending;
 if(!presented)return due && !deferred;
 if(due)decide(true);
 pending=false;
 return due;
}

/* The card's heading, from the version as known now: a lookup that recovers changes it on the next frame. */
PSX3D_COLD const char *bb_whatsnew_title(void)
{
 static char title[48];
 snprintf(title,sizeof(title),bb_app_test_build()?"Coming in %s":"What's new in %s",BB_CHANGELOG_VERSION);
 return title;
}
