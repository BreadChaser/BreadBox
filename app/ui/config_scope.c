#include "config_scope.h"
#include "safefile.h"
#include <errno.h>

#define SCOPE_FILE_MAX (64*1024)   /* a settings file is a few hundred bytes: a bigger one is unreadable (kept as it is, never read, never written) */

bb_scope_read bb_scope_read_file(const char *path, bool (*parse)(FILE *,void *), void *data)
{
 FILE *f=safe_text_open(path,SCOPE_FILE_MAX);
 if(!f && errno==EFBIG)return BB_SCOPE_UNREADABLE;
 if(!f)return errno==ENOENT && safe_name(path,NULL)==SAFE_NAME_ABSENT ? BB_SCOPE_MISSING : BB_SCOPE_UNREADABLE;
 bool complete=parse(f,data) && feof(f) && !ferror(f);
 if(fclose(f) || !complete)return BB_SCOPE_PARTIAL;
 return BB_SCOPE_READ;
}

/* Parse into caller-owned scratch space and publish it only on READ. A
 * temporary file alone may be torn. With the primary missing, a backup read
 * through a successful close is used where it is: reading renames nothing (a
 * start refused afterwards leaves every copy as it was); the next write puts
 * a primary back. */
bb_scope_read bb_scope_load(const char *path, bool (*parse)(FILE *,void *), void *data)
{
 char backup[528];
 int n=snprintf(backup,sizeof(backup),"%s.bak",path);
 if(n<0 || n>=(int)sizeof(backup))return BB_SCOPE_UNREADABLE;
 bb_scope_read result=bb_scope_read_file(path,parse,data);
 if(result!=BB_SCOPE_MISSING)return result;
 /* Text transactions never recover from a temporary file. The next
  * safe_begin replaces any abandoned temporary from the first write. */
 result=bb_scope_read_file(backup,parse,data);
 if(result==BB_SCOPE_READ && safe_name(path,NULL)!=SAFE_NAME_ABSENT)return BB_SCOPE_UNREADABLE;
 return result;
}
