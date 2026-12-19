/* Theme pack registry and INI parser are resident. The app supplies file/dir I/O. */
#include "theme_pack.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "cold_code.h"
#include "resident_module.h"
#include "theme_pack_io.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

extern void log_printf(const char *fmt, ...) __attribute__((weak));
extern int theme_pack_active_index_hook(void) __attribute__((weak));
extern int config_paper_style(void) __attribute__((weak));

BB_MENU_OBJECT_TEXT_CONST;

static const bb_theme_pack_api *tp_mod;

static void *tp_io_dir_open(const char *path) { return opendir(path); }
static const char *tp_io_dir_next(void *dp)
{
 struct dirent *e = readdir((DIR *)dp);
 return e ? e->d_name : NULL;
}
static void tp_io_dir_close(void *dp) { closedir((DIR *)dp); }
static long tp_io_reg_size(const char *path)
{
 struct stat st;
 return (stat(path, &st) == 0 && S_ISREG(st.st_mode)) ? (long)st.st_size : -1L;
}
static bool tp_io_is_dir(const char *path)
{
 struct stat st;
 return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
static bool tp_io_is_symlink(const char *path)
{
 struct stat st;
 return lstat(path, &st) == 0 && S_ISLNK(st.st_mode);
}
static int tp_io_active_index(void)
{
 return theme_pack_active_index_hook ? theme_pack_active_index_hook() : 0;
}
static int tp_io_paper_style(void)
{
 return config_paper_style ? config_paper_style() : -1;
}
static void tp_io_log(const char *msg, const char *a1, const char *a2)
{
 if (!log_printf) return;
 if (a2) log_printf("themes: %s (%s: %s)\n", msg, a1 ? a1 : "", a2);
 else if (a1) log_printf("themes: %s (%s)\n", msg, a1);
 else log_printf("themes: %s\n", msg);
}

static const bb_theme_pack_io io = {
 .fopen = fopen,
 .fread = fread,
 .fclose = fclose,
 .malloc = malloc,
 .free = free,
 .snprintf = snprintf,
 .dir_open = tp_io_dir_open,
 .dir_next = tp_io_dir_next,
 .dir_close = tp_io_dir_close,
 .reg_size = tp_io_reg_size,
 .is_dir = tp_io_is_dir,
 .active_index = tp_io_active_index,
 .log_msg = tp_io_log,
 .paper_style = tp_io_paper_style,
 .is_symlink = tp_io_is_symlink,
};

void bb_theme_pack_bind(void)
{
 tp_mod = bb_resident_exports_get()->theme_pack;
 tp_mod->bind(&io);
}

const char *theme_pack_room_style_id(const bb_theme_pack *pack) { return tp_mod->room_style_id(pack); }
bool theme_pack_room_path(const bb_theme_pack *pack, char *out, size_t cap) { return tp_mod->room_path(pack, out, cap); }
bool theme_pack_poster_path(const bb_theme_pack *pack, char *out, size_t cap) { return tp_mod->poster_path(pack, out, cap); }
bool theme_pack_props_path(const bb_theme_pack *pack, char *out, size_t cap) { return tp_mod->props_path(pack, out, cap); }
bool theme_pack_font_path(const bb_theme_pack *pack, char *out, size_t cap) { return tp_mod->font_path(pack, out, cap); }
int theme_pack_load_builtins(void) { return tp_mod->load_builtins(); }
int theme_pack_scan_sd(void) { return tp_mod->scan_sd(); }
int theme_pack_scan_extras(const char *fonts_dir, const char *icons_dir) { return tp_mod->scan_extras(fonts_dir, icons_dir); }
int theme_pack_sd_font_count(void) { return tp_mod->sd_font_count(); }
const char *theme_pack_sd_font_name(int i) { return tp_mod->sd_font_name(i); }
int theme_pack_sd_icons_count(void) { return tp_mod->sd_icons_count(); }
const char *theme_pack_sd_icons_name(int i) { return tp_mod->sd_icons_name(i); }
bool theme_pack_sd_font_path(const char *name, char *out, size_t cap) { return tp_mod->sd_font_path(name, out, cap); }
bool theme_pack_sd_icon_path(const char *pack, const char *icon, char *out, size_t cap) { return tp_mod->sd_icon_path(pack, icon, out, cap); }
void theme_pack_registry_clear(void) { tp_mod->registry_clear(); }
int theme_pack_sd_count(void) { return tp_mod->sd_count(); }
uint32_t theme_pack_sd_generation(void) { return tp_mod->sd_generation(); }
const bb_theme_pack *theme_pack_sd_get(int sd_index) { return tp_mod->sd_get(sd_index); }
int theme_pack_sd_find(const char *saved_or_raw_id) { return tp_mod->sd_find(saved_or_raw_id); }
const bb_theme_pack *theme_pack_get(int index) { return tp_mod->get(index); }
const bb_theme_pack *theme_pack_active(void) { return tp_mod->active(); }

#else
#include "../../modules/resident/theme_pack.c"
#endif
