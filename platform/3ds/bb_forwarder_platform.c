#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "boxart.h"
#include <sys/stat.h>

#include "app_log.h"
#include "bb_forwarder_platform.h"
#include "bb_forwarder_icon.h"
#include "bb_forwarder_identity.h"
#include "bb_registry.h"
#include "library_model.h"
#include "bb_writers.h"
#include "cold_code.h"

BB_MENU_OBJECT;

static bool title_count(bool sd, uint32_t *count)
{
 return R_SUCCEEDED(AM_GetTitleCount(sd ? MEDIATYPE_SD : MEDIATYPE_NAND, count));
}

static bool title_list(bool sd, uint32_t cap, uint64_t *ids, uint32_t *count)
{
 return R_SUCCEEDED(AM_GetTitleList(count, sd ? MEDIATYPE_SD : MEDIATYPE_NAND, cap, ids));
}

static bool title_product(uint64_t id, char *product)
{
 return R_SUCCEEDED(AM_GetTitleProductCode(MEDIATYPE_SD, id, product));
}

static bb_forwarder_presence title_content(uint64_t id, uint32_t *content_id, unsigned *index)
{
 u32 count = 0;
 AM_ContentInfo info;
 if (R_FAILED(AM_GetNumExistingContentInfos(&count, id, MEDIATYPE_SD)))
  return BB_FW_TITLE_UNKNOWN;
 // Two or more: an update AM did not finish. The title stays ours; the
 // ownership checks read its .code, not a content ID.
 u32 listed = 0;
 if (!count)
  return BB_FW_TITLE_FOREIGN;
 if (R_FAILED(AM_ListExistingContentInfos(&listed, &info, 0, 1, id, MEDIATYPE_SD)) || listed != 1)
  return BB_FW_TITLE_UNKNOWN;
 *index = info.index;
 *content_id = info.contentId;
 return count == 1 ? BB_FW_TITLE_READ : BB_FW_TITLE_MIXED;
}

static bool title_version(uint64_t id, uint16_t *version)
{
 AM_TitleInfo info;
 if (R_FAILED(AM_GetTitleInfo(MEDIATYPE_SD, 1, &id, &info)))
  return false;
 *version = info.version;
 return true;
}

static bool sd_free(uint64_t *bytes)
{
 FS_ArchiveResource res;
 if (R_FAILED(FSUSER_GetArchiveResource(&res, SYSTEM_MEDIATYPE_SD)))
  return false;
 *bytes = (uint64_t)res.freeClusters * res.clusterSize;
 return true;
}

static bool code_open(uint64_t id, uint32_t *handle)
{
 u32 archive[] = {(u32)id, (u32)(id >> 32), MEDIATYPE_SD, 0};
 static const u32 code[] = {0, 0, 2, 0x646f632e, 0x65};
 return R_SUCCEEDED(FSUSER_OpenFileDirectly(handle, ARCHIVE_SAVEDATA_AND_CONTENT,
  (FS_Path){PATH_BINARY, sizeof(archive), archive},
  (FS_Path){PATH_BINARY, sizeof(code), code}, FS_OPEN_READ, 0));
}

static bool install_begin(uint32_t *handle) { return R_SUCCEEDED(AM_StartCiaInstall(MEDIATYPE_SD, handle)); }
static void install_cancel(uint32_t handle)
{
 Result rc = AM_CancelCIAInstall(handle);
 if (R_FAILED(rc))
  log_printf("forwarder: AM cancel failed rc=%08lx\n", (unsigned long)rc);
}

// The shortcut start's search reads the wait (forwarder_wait.c): its card, B
// and the card's Cancel. The install keeps reading B alone.
static bool cancel_search(void)
{
 if (bb_forwarder_waiting())
  return bb_forwarder_wait_canceled();
 if (!aptMainLoop())
  return true;
 hidScanInput();
 return (hidKeysDown() & KEY_B) != 0;
}

// The index has an end of its own; a system's final list may never become
// ready (a PlayStation list allocation that keeps failing): 30 s after the
// index ended the search gives up. A suspend inside that window counts.
static u64 settle_since BB_MENU_BSS;
static bool yield_search(bool settling)
{
 u64 now = osGetTime();
 if (!settling)
  settle_since = 0;
 else if (!settle_since)
  settle_since = now;
 else if (now - settle_since > 30000)
  return false;
 svcSleepThread(1000000);
 return true;
}

extern bool bb_forwarder_media_cancel_scan(void);
extern void bb_forwarder_media_cancelable(bool on);

static bool cancel_card(void)
{
 if (!aptMainLoop())
  return true;
 return bb_forwarder_media_cancel_scan();
}

static const char *system_id(const bb_system_t *system) { return system->id; }

static bool library_final(const bb_system_t *system)
{
 return system->shell && system->shell->library_final ?
        system->shell->library_final() : bb_index_complete();
}

static bool cart_identity(const bb_system_t *system, const char *path, bb_content_id *out, const bb_forwarder_poll *poll)
{
 bool handled;
 bool ok = bb_forwarder_cart_adapter(system, path, out, poll, &handled);
 return handled ? ok : system->identify && system->identify(path, NULL, out, NULL, 0);
}

static BB_MENU_DATA const bb_forwarder_menu_io menu_io = {
 .open = fopen, .seek = fseek, .tell = ftell, .read = fread, .getc = fgetc, .error = ferror, .close = fclose,
 .session_active = bb_session_active, .item = bb_library_item, .identity_adapter = bb_forwarder_identity_adapter, .cart_identity = cart_identity,
 .cover = covers_forwarder_icon,
 .stat_path = stat, .cancel_search = cancel_search, .yield_search = yield_search, .generation = bb_index_system_generation,
 .index_service = bb_index_service, .index_poll = bb_index_poll, .library_final = library_final, .system_id = system_id,
 .index_status = bb_index_status, .index_root = bb_index_root, .count = bb_system_library_count,
 .launch_row = bb_library_launch_row,
 .cancel_card = cancel_card, .cancelable = bb_forwarder_media_cancelable,
};

BB_MENU_DATA const bb_forwarder_platform bb_forwarder_platform_3ds = {
 .homebrew = envIsHomebrew, .closing = aptShouldClose, .service_open = amInit, .service_close = amExit,
 .writer_begin = bb_writer_begin, .writer_end = bb_writer_end, .candidates = safe_candidates, .name = safe_name,
 .load = safe_load, .release = safe_release, .write = safe_write, .verify = safe_verify,
 .publish = safe_publish_fresh, .remove_file = remove,
 .title_count = title_count, .title_list = title_list, .product = title_product, .content = title_content, .version = title_version, .sd_free = sd_free,
 .code_open = code_open, .code_size = FSFILE_GetSize, .code_read = FSFILE_Read, .code_close = FSFILE_Close,
 .begin = install_begin, .write_chunk = FSFILE_Write, .finish = AM_FinishCiaInstall, .cancel = install_cancel,
 .menu = &menu_io, .ps1 = &bb_forwarder_ps1_ports, .alloc = malloc, .dealloc = free, .format = snprintf,
 .digest = bb_forwarder_digest, .serial = boxart_serial_norm,
};
