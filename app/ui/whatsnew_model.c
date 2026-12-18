#include <string.h>
#include "cold_code.h"
#include "whatsnew.h"

PSX3D_COLD bool bb_whatsnew_changed(bool had_data, const char *seen, const char *version, bool has_highlights)
{
 (void)had_data;
 if(!version || !*version || !has_highlights)return false;
 if(seen && *seen)return strcmp(seen,version)!=0;
 return true;
}
