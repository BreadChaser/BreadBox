/* BIOS catalogue is resident. The app supplies directory/stat/clock/GBA hooks. */
#include "bb_bios.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "bb_bios_io.h"
#include "cold_code.h"
#include "config_scope.h"
#include "resident_module.h"
#include <3ds.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>

BB_MENU_OBJECT_TEXT_CONST;

static const bb_bios_catalog_api *bios_mod;

static void *bios_io_dir_open(const char *path) { return opendir(path); }
static const char *bios_io_dir_next(void *dp, int *err_out)
{
 errno = 0;
 struct dirent *ent = readdir((DIR *)dp);
 *err_out = errno;
 return ent ? ent->d_name : NULL;
}
static int bios_io_dir_close(void *dp) { return closedir((DIR *)dp); }
static int bios_io_stat_reg(const char *path, uint32_t *size_out, uint32_t *mtime_out)
{
 struct stat st;
 if (stat(path, &st)) return errno == ENOENT ? 0 : -1;
 if (!S_ISREG(st.st_mode) || (uint64_t)st.st_size > UINT32_MAX) return 0;
 *size_out = (uint32_t)st.st_size;
 *mtime_out = (uint32_t)st.st_mtime;
 return 1;
}
static int bios_io_scope_read(const char *path, bool (*read_fn)(FILE *, void *), void *data)
{
 return (int)bb_scope_read_file(path, read_fn, data);
}
static uint64_t bios_io_scan_ms(void) { return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000); }

static const bb_bios_io io = {
 .dir_open = bios_io_dir_open,
 .dir_next = bios_io_dir_next,
 .dir_close = bios_io_dir_close,
 .stat_reg = bios_io_stat_reg,
 .scope_read_file = bios_io_scope_read,
 .scan_ms = bios_io_scan_ms,
 .io_gba_image_size = bb_gba_bios_image_size,
 .io_gba_classify = bb_bios_classify_gba,
};

void bb_bios_bind(void)
{
 bios_mod = bb_resident_exports_get()->bios_catalog;
 bios_mod->bind(&io);
}

void bb_bios_refresh(void) { bios_mod->refresh(); }
void bb_bios_settings_begin(void) { bios_mod->settings_begin(); }
void bb_bios_forget(void) { bios_mod->forget(); }
void bb_bios_recheck_file(uint32_t crc) { bios_mod->recheck_file(crc); }
const char *bb_bios_label(bb_bios_system system, int value) { return bios_mod->label(system, value); }
int bb_bios_step(bb_bios_system system, int value, int direction) { return bios_mod->step(system, value, direction); }
bool bb_bios_from_text(const char *text, int *value) { return bios_mod->from_text(text, value); }
const char *bb_bios_to_text(int value, char out[9]) { return bios_mod->to_text(value, out); }
const bb_bios_entry *bb_bios_resolve_other(bb_bios_system system, int value, unsigned region,
                                           const bb_bios_entry *exclude)
{
 return bios_mod->resolve_other(system, value, region, exclude);
}
const bb_bios_entry *bb_bios_resolve(bb_bios_system system, int value, unsigned region)
{
 return bios_mod->resolve(system, value, region);
}
void bb_bios_validate_gba(const char *name) { bios_mod->validate_gba(name); }
bool bb_bios_prepare_launch(bb_bios_system system, int value) { return bios_mod->prepare_launch(system, value); }

#else
#include "../../modules/resident/bb_bios.c"
#endif
