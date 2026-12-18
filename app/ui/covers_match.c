#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "bb_system.h"
#include "fs_path.h"
#include "covers_match.h"

// ---------------------------------------------------------------- names

// libretro-thumbnails replaces these characters with '_' in file names
void covers_thumb_name(const char *key, char *out, size_t len)
{
	size_t n = 0;
	for (const char *p = key; *p && n < len - 1; p++)
		out[n++] = strchr("&*/:`<>?\\|\"", *p) ? '_' : *p;
	out[n] = 0;
}

void covers_url_escape(const char *in, char *out, size_t len)
{
	static const char hex[] = "0123456789ABCDEF";
	size_t n = 0;
	for (const unsigned char *p = (const unsigned char *)in; *p && n < len - 4; p++) {
		if (isalnum(*p) || strchr("-_.~", *p)) {
			out[n++] = *p;
		} else {
			out[n++] = '%';
			out[n++] = hex[*p >> 4];
			out[n++] = hex[*p & 15];
		}
	}
	out[n] = 0;
}

static __attribute__((noinline, section(".bb_menu.text.covers_path_at")))
void covers_path_at(const char *root, const char *key, const char *ext, char *out, size_t len)
{
	char name[256];
 const char *slash=strchr(key,'/');
 char id[16];if(slash && (size_t)(slash-key)<sizeof(id)) {
  snprintf(id,sizeof(id),"%.*s",(int)(slash-key),key);
  const bb_system_t *system=bb_system_by_id(id);
  if(!system)return;
  char folder[512],file[280];
  const char *stem=slash+1;
#ifdef BB_COVER_MULTIDB
  unsigned count=covers_database_count(system->cover_db);
  if(count>1 && stem[0]>='0' && (unsigned)(stem[0]-'0')<count && stem[1]=='/'){
   /* Owner-supplied PNGs keep the shared folder. Downloaded art must use
    * a separate cache for each database, including after an upgrade. */
   if(strcmp(ext,".png")){
    size_t n=strlen(id);
    if(n+3>sizeof(id)){out[0]=0;return;}
    id[n]='/';id[n+1]=stem[0];id[n+2]=0;
   }
   stem+=2;
  }
#endif
  covers_thumb_name(stem,name,sizeof(name));
  if(snprintf(file,sizeof(file),"%s%s",name,ext)>=(int)sizeof(file) || !fs_path_join(folder,sizeof(folder),root,id) || !fs_path_join(out,len,folder,file))out[0]=0;
  return;
 }
	covers_thumb_name(key, name, sizeof(name));
	char file[280];
 if(snprintf(file,sizeof(file),"%s%s",name,ext)>=(int)sizeof(file) || !fs_path_join(out,len,root,file))out[0]=0;
}

void covers_cache_path(const char *key, const char *ext, char *out, size_t len)
{
	covers_path_at(BBP_COVER_CACHE_DIR, key, ext, out, len);
}

__attribute__((section(".bb_menu.text.covers_legacy_path")))
void covers_legacy_path(const char *key, const char *ext, char *out, size_t len)
{
	covers_path_at(COVER_DIR, key, ext, out, len);
}

#ifdef BB_COVER_MULTIDB
#include "cold_code.h"
/* Game Boy builds only; in the layout's gaps so such a build keeps the shipping layout. */
BB_MENU_CONST static const char separator[] = "|";   /* not a new string in the shipping pool */
BB_MENU_CODE unsigned covers_database_count(const char *list)
{
	if (!list || !*list) return 0;
	unsigned n = 1;
	for (; *list; list++) n += *list == '|';
	return n;
}

BB_MENU_CODE bool covers_database(const char *list, unsigned index, char *out, size_t len)
{
	if (!list || !len || index >= covers_database_count(list)) return false;
	while (index--) list = strchr(list, '|') + 1;
	size_t n = strcspn(list, separator);
	if (n >= len) return false;
	memcpy(out, list, n);
	out[n] = 0;
	return true;
}

BB_MENU_CODE int covers_database_for_path(const char *list, const char *const *extensions, const char *path)
{
	unsigned count = covers_database_count(list);
	if (count < 2 || !extensions || !path) return -1;
	const char *ext = strrchr(path, '.');
	if (!ext) return -1;
	for (unsigned i = 0; i < count && i < 10 && extensions[i]; i++)
		if (!strcasecmp(ext, extensions[i])) return (int)i;
	return -1;
}
#endif
