/* Which What's new notice this start shows and what it marks as seen (whatsnew.c calls in). */
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "cold_code.h"
#include "whatsnew.h"
#include "whatsnew_text.h"
#include "app_policy.h"
#include "app_version.h"

/* The seen value keeps two halves, "<release>|<build>": the release CIA reads and writes only the first, a
 * test CIA or a .3dsx built from the same version only the second (its build), so neither marks the other's
 * notice as seen. While the installed number is unknown (a failed lookup) nothing is decided or written:
 * the decision waits for the next due check or presentation. */
static bool pending, had_data, undecided;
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
 char before[BB_SEEN_VERSION_CAP];memcpy(before,config_seen_version,sizeof(before));
 char next[2*BB_SEEN_VERSION_CAP+2];
 if(release)snprintf(next,sizeof(next),other[0]?"%s|%s":"%s",key,other);
 else snprintf(next,sizeof(next),"%s|%s",other,key);
 if(strlen(next)>=sizeof(config_seen_version))   /* never cut a half: keep this build's own */
  snprintf(next,sizeof(next),release?"%s":"|%s",key);
 snprintf(config_seen_version,sizeof(config_seen_version),"%.*s",(int)sizeof(config_seen_version)-1,next);
 if(!config_save_sync()){memcpy(config_seen_version,before,sizeof(before));pending=false;}
}
PSX3D_COLD void bb_whatsnew_seen_boot(bool had)
{
 had_data=had;
 decide(false);
}

PSX3D_COLD bool bb_whatsnew_seen_take(bool presented)
{
 if(undecided)decide(false);
 bool due=pending;
 if(!presented)return due;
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
