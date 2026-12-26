#include <stdint.h>
#include <string.h>
#include <strings.h>
#include "../../core/libpcsxcore/cdriso.h"
#include "bb_forwarder_platform.h"
#include "boxart.h"
#include "cold_code.h"
#include "library.h"
#include "ps1_playlist.h"
#include "ps1_progress_paths.h"

BB_MENU_OBJECT_TEXT_CONST;

static const char *disc_path(int row, unsigned disc)
{
 const game_t *game = library_get(row);
 return game && game->ndiscs > 0 && game->ndiscs <= BB_FORWARDER_DISCS &&
        disc < (unsigned)game->ndiscs ? game->discs[disc] : NULL;
}

const bb_forwarder_ps1_io bb_forwarder_ps1_ports = {
 .disc_path = disc_path,
 .list_each = ps1_list_each,
 .disc_select = &cdrIsoMultidiskSelect,
 .disc_count = &cdrIsoMultidiskCount,
 .open = ISOopen,
 .close = ISOclose,
 .tracks = ISOgetTN,
 .track_time = ISOgetTD,
 .read_track = ISOreadTrack,
};

#if BB_PS1_FOLDERS
enum { DISC_SECTOR = 2048, DISC_DIR_LIMIT = 128 * 1024 };

static uint32_t disc_le32(const uint8_t *p)
{
 return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t disc_sectors(const uint8_t time[3])
{
 return ((uint32_t)time[0] * 60 + time[1]) * 75 + time[2];
}

static bool disc_is_m3u(const char *path)
{
 const char *dot = strrchr(path, '.');
 return dot && !strcasecmp(dot, ".m3u");
}

static bool disc_take_first(const char *entry, void *ctx)
{
 char *out = ctx;
 size_t n = strlen(entry);
 if (n && n < 512)
  memcpy(out, entry, n + 1);
 return true;
}

static bool disc_is_system_cnf(const uint8_t *name, size_t len)
{
 if (len >= 2 && name[len - 2] == ';' && name[len - 1] == '1')
  len -= 2;
 return len == 10 && !strncasecmp((const char *)name, "SYSTEM.CNF", 10);
}

static bool disc_valid_serial(const char *s)
{
 for (int i = 0; i < 9; i++) {
  unsigned char c = (unsigned char)s[i];
  if (i < 4 ? (c < 'A' || c > 'Z') : (c < '0' || c > '9'))
   return false;
 }
 return s[9] == 0 && strcmp(s, "SLUS99999") != 0;
}

static bool disc_read_sector(uint32_t lba, uint8_t out[DISC_SECTOR])
{
 lba += 150;
 uint8_t time[3] = {(uint8_t)(lba / 4500), (uint8_t)(lba / 75 % 60), (uint8_t)(lba % 75)};
 uint8_t raw[2352];
 if (ISOreadTrack(time, raw))
  return false;
 unsigned off = raw[15] == 1 && raw[0] == 0 && raw[1] == 0xff ? 16 : 24;
 memcpy(out, raw + off, DISC_SECTOR);
 return true;
}

static bool disc_serial_from_open(uint32_t track_len, char serial[10])
{
 uint8_t buf[DISC_SECTOR + 1];
 if (track_len <= 16 || !disc_read_sector(16, buf) || memcmp(buf, "\1CD001\1", 7) || buf[156] < 34)
  return false;
 if (!(buf[156 + 25] & 2))
  return false;
 uint32_t dir = disc_le32(buf + 158), dsize = disc_le32(buf + 166);
 if (!dsize || dsize > DISC_DIR_LIMIT || dir >= track_len ||
     ((uint64_t)dsize + DISC_SECTOR - 1) / DISC_SECTOR > track_len - dir)
  return false;
 uint32_t cnf_lba = 0, cnf_size = 0;
 bool found = false;
 for (uint32_t at = 0; at < dsize && !found; at += DISC_SECTOR) {
  if (!disc_read_sector(dir + at / DISC_SECTOR, buf))
   return false;
  size_t limit = dsize - at < DISC_SECTOR ? dsize - at : DISC_SECTOR;
  for (size_t i = 0; i < limit && buf[i]; i += buf[i]) {
   const uint8_t *p = buf + i;
   if (p[0] < 34 || p[0] > limit - i || p[32] > p[0] - 33)
    return false;
   if (disc_is_system_cnf(p + 33, p[32])) {
    if (p[25] & 2)
     return false;
    cnf_lba = disc_le32(p + 2);
    cnf_size = disc_le32(p + 10);
    found = true;
    break;
   }
  }
 }
 if (!found || !cnf_size || cnf_lba >= track_len ||
     ((uint64_t)cnf_size + DISC_SECTOR - 1) / DISC_SECTOR > track_len - cnf_lba)
  return false;
 if (!disc_read_sector(cnf_lba, buf))
  return false;
 buf[cnf_size < DISC_SECTOR ? cnf_size : DISC_SECTOR] = 0;
 char tmp[10] = {0};
 if (!boxart_serial_from_cnf((const char *)buf, tmp) || !disc_valid_serial(tmp))
  return false;
 memcpy(serial, tmp, 10);
 return true;
}

static bool disc_read_serial(const char *path, char serial[10])
{
 if (!path || !path[0])
  return false;
 char first[512] = {0};
 if (disc_is_m3u(path)) {
  if (!ps1_list_each(path, disc_take_first, first) || !first[0] || disc_is_m3u(first))
   return false;
  path = first;
 }
 unsigned prev_sel = cdrIsoMultidiskSelect, prev_cnt = cdrIsoMultidiskCount;
 cdrIsoMultidiskSelect = 0;
 bool ok = false;
 if (ISOopen(path) == 0) {
  uint8_t tracks[2], start[3], end[3];
  if (!ISOgetTN(tracks) && !ISOgetTD(1, start) &&
      !ISOgetTD(tracks[1] > 1 ? 2 : 0, end) &&
      disc_sectors(start) == 150 && disc_sectors(end) > 150) {
   ok = disc_serial_from_open(disc_sectors(end) - 150, serial);
  }
 }
 ISOclose();
 cdrIsoMultidiskSelect = prev_sel;
 cdrIsoMultidiskCount = prev_cnt;
 return ok;
}

/* Save Slots identity lookup: reuse ps1_settings_identity when the game already
 * has a .id record; for never-played games read the serial directly from disc
 * without creating a .id file, failing closed if the disc cannot be checked. */
bool ps1_slot_disc_identity(const char *path, const char *base, char *name, size_t cap, char serial[10])
{
 if (!ps1_settings_identity(path, base, name, cap, serial))
  return false;
 if (serial[0])
  return true;
 return disc_read_serial(path, serial);
}
#endif
