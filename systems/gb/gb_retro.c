/* Gambatte-specific libretro policy. GPL-2.0-or-later. */
#include "gb_retro.h"
#include "core/libgambatte/include/bb_gb_state_format.h"

#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cold_code.h"
#include "gb_cart.h"
#include "gb_mem.h"

/* A Game Boy file: all of it goes to the layout's gaps (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;

/* The shared host sets up one core at a time. The guarded core entries own
 * the validity of the backing memory on the device. */
static const bb_retro_core *gambatte;

/* Original Game Boy pictures: black and white (the core's plain output) unless
 * the player picks a colored look. Game Boy Color cartridges ignore it. */
#define BOOT {"gambatte_gb_bootloader", "disabled"}
#define LOOK(palette) {"gambatte_gb_colorization", "internal"}, {"gambatte_gb_internal_palette", palette}
static const struct retro_variable options[BB_GB_PALETTES][4] = {
 {BOOT, {"gambatte_gb_colorization", "custom"}, {NULL, NULL}},   /* gray from our own palette file (bb_gb_retro_gray_file): the core's built-in table cannot make a full white */
 {BOOT, LOOK("GB - DMG"), {NULL, NULL}},
 {BOOT, LOOK("GB - Pocket"), {NULL, NULL}},
 {BOOT, {"gambatte_gb_colorization", "auto"}, {"gambatte_gb_internal_palette", "GBC - Dark Green"}, {NULL, NULL}},
 {BOOT, {"gambatte_gb_colorization", "SGB"}, {NULL, NULL}},
 {BOOT, LOOK("GB - Light"), {NULL, NULL}},
 {BOOT, LOOK("GBC - Pastel Mix"), {NULL, NULL}},
 {BOOT, LOOK("GBC - Brown"), {NULL, NULL}},
 {BOOT, LOOK("GBC - Blue"), {NULL, NULL}},
 {BOOT, LOOK("GBC - Red"), {NULL, NULL}},
 {BOOT, LOOK("GBC - Yellow"), {NULL, NULL}},
 {BOOT, LOOK("GBC - Inverted"), {NULL, NULL}}
};

static size_t rtc_size(void)
{
 size_t size = gambatte->get_memory_size(RETRO_MEMORY_RTC);
 return size == BB_GB_RTC_BYTES ? size : 0;
}

static bool rtc_get(void *out, size_t size)
{
 const void *rtc = gambatte->get_memory_data(RETRO_MEMORY_RTC);
 if(!rtc || size != BB_GB_RTC_BYTES || size != rtc_size())
  return false;
 memcpy(out, rtc, size);
 return true;
}

/* The core keeps the whole clock (base and halt time, halt and day-carry flags, latched registers) in these
 * bytes; replacing them replaces the live clock. The unused bytes of either clock must be zero. */
static bool rtc_set(const void *in, size_t size)
{
 void *rtc = gambatte->get_memory_data(RETRO_MEMORY_RTC);
 if(!rtc || size != BB_GB_RTC_BYTES || size != rtc_size())
  return false;
 const unsigned char *bytes = in;
 if(bytes[22] || bytes[23] || bytes[21] > 1)
  return false;
 memcpy(rtc, in, size);
 return true;
}

static bb_launch *session;

void bb_gb_retro_session(bb_launch *launch)
{
 session = launch;
}

/* A launch with no buffer (game->data NULL: the device runner for large cartridges) lets the core read the file itself,
 * straight into its own ROM array, so the game exists once in memory. The file is opened once and its size fixed
 * there; the head the core decides on (type, RAM, color) is read first, the body in ONE read afterwards, and the body
 * must start with those very bytes, end exactly at the fixed size and leave the file unchanged (size and time before
 * and after): a cartridge that changed during loading refuses the launch. The same pass feeds the digest that names
 * the save family. */
enum { HEAD_BYTES = 0x200 };
static struct {
 const char *archive;
 int fd;
 bool opened;   /* fd is ours (a zeroed struct holds descriptor 0) */
 bb_gb_digest digest;
 size_t size;
 long long mtime;
 unsigned char head[HEAD_BYTES];
 bool have_head, body;
} stream BB_SESSION_BSS;   /* session-only (opened by the launch, closed by its release): the core's arena slot */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE bool bb_gb_loaded_caption(bb_gb_caption *caption)
{
 if(!stream.have_head)return false;
 bb_gb_caption_read(stream.head,caption);
 return true;
}
#endif

static void stream_close(void)
{
 if(stream.opened)
  close(stream.fd);
 stream.archive=NULL;
 stream.opened = false;
 stream.fd = -1;
}

/* The file is read with lseek and read (the device libc has no p-read call): no stdio buffer can serve bytes from before a change. */
static bool read_at(int fd, void *dst, size_t bytes, off_t offset)
{
 unsigned char *out = dst;
 if(lseek(fd, offset, SEEK_SET) != offset)
  return false;
 while(bytes) {
  ssize_t got = read(fd, out, bytes > (1u << 20) ? (1u << 20) : bytes);
  if(got <= 0)
   return false;
  out += got, bytes -= (size_t)got;
 }
 return true;
}

/* The core's weak hooks (cartridge.cpp, libretro.cpp): calls from the core into the frontend, so the core's memory depth is
 * cleared while they run (gb_mem.h). */
static bool head_read(void *dst, unsigned bytes)
{
 if(bytes > HEAD_BYTES)
  return false;
 if(!stream.have_head) {
  if(!stream.opened || !read_at(stream.fd, stream.head, HEAD_BYTES, 0))
   return false;
  stream.have_head = true;
 }
 memcpy(dst, stream.head, bytes);
 return true;
}

static bool stat_of(int fd, long long *size, long long *mtime)
{
 struct stat st;
 if(fstat(fd, &st))
  return false;
 *size = st.st_size, *mtime = (long long)st.st_mtime;
 return true;
}

/* The whole file in one read, straight into the core's ROM array. The digest of those bytes names the save family: the
 * launch's key and CRC are settled here, before the core goes on (the runner builds its file names after the open). */
static bool body_read(void *dst, unsigned bytes)
{
 long long size_before, mtime_before, size_after, mtime_after;
 unsigned char extra;
 bool archive=stream.archive!=NULL;
 bool ok;
 if(archive){
  bb_gb_member m;
  ok=stream.have_head && !stream.body && bytes==stream.size &&
     bb_gb_zip_read(stream.archive,&m,dst,bytes,&stream.digest,NULL,NULL) &&
     !memcmp(dst,stream.head,HEAD_BYTES);
 }else ok = stream.opened && stream.have_head && !stream.body && bytes == stream.size &&
           stat_of(stream.fd, &size_before, &mtime_before) && (size_t)size_before == stream.size && mtime_before == stream.mtime &&
           read_at(stream.fd, dst, bytes, 0) &&
           (lseek(stream.fd, (off_t)bytes, SEEK_SET) == (off_t)bytes && read(stream.fd, &extra, 1) == 0) &&   /* ends exactly at the fixed size */
           stat_of(stream.fd, &size_after, &mtime_after) && size_after == size_before && mtime_after == mtime_before &&
           !memcmp(dst, stream.head, HEAD_BYTES);   /* the bytes the core decided on are the bytes it runs */
 stream_close();   /* nothing is read from the file again */
 if(!ok)
  return false;
 stream.body = true;
 if(!archive)bb_gb_digest_add(&stream.digest, dst, bytes);
 char storage[BB_KEY_LEN], listed[BB_KEY_LEN];
 uint32_t crc;
 if(!bb_gb_digest_key(&stream.digest, storage, &crc))
  return false;
 if(session) {
  /* The same identity the buffered path checks: the listing key of the bytes that run is the one the launch recorded. */
  if(!bb_gb_key_from_bytes(dst,bytes,listed))return false;
  if(strcmp(listed, session->id.key))
   return false;
  memcpy(session->id.key, storage, sizeof(session->id.key));
  session->id.crc = crc;
 }
 return true;
}

BB_MENU_CODE bool bb_gb_core_head(void *dst, unsigned bytes)
{
 unsigned depth = bb_gb_mem_callback_begin();
 bool ok = head_read(dst, bytes);
 bb_gb_mem_callback_end(depth);
 return ok;
}

BB_MENU_CODE bool bb_gb_core_body(void *dst, unsigned bytes)
{
 unsigned depth = bb_gb_mem_callback_begin();
 bool ok = body_read(dst, bytes);
 bb_gb_mem_callback_end(depth);
 return ok;
}

static size_t stream_size(const char *path)
{
 bb_gb_member m;
 return bb_gb_zip_path(path) && bb_gb_zip_read(path,&m,NULL,0,NULL,NULL,NULL)?m.size:0;
}

static bool prepare(const struct retro_game_info *game)
{
 stream_close();
 stream.body = stream.have_head = false;
 char key[BB_KEY_LEN], storage[BB_KEY_LEN];
 uint32_t crc;
 if(!game->data) {
  /* The listing key must still be the file's (a file swapped since identification fails); then open it for the core. */
  bb_content_id id = {0};
  char error[96];
  if(bb_gb_zip_path(game->path)){
   bb_gb_member m;
   if(!bb_gb_zip_read(game->path,&m,NULL,0,NULL,NULL,NULL) || m.size!=game->size ||
      !bb_gb_accepts(m.head,m.size))return false;
   memcpy(stream.head,m.head,HEAD_BYTES);
   stream.have_head=true;
   stream.archive=game->path;
   stream.size=m.size;
   return true;
  }
  if(!game->path || (session && (!bb_gb_identify(game->path, NULL, &id, error, sizeof(error)) || strcmp(id.key, session->id.key))) ||
     (stream.fd = open(game->path, O_RDONLY)) < 0)
   return false;
  stream.opened = true;
  long long size, mtime;
  if(!stat_of(stream.fd, &size, &mtime) || (size_t)size != game->size) {
   stream_close();
   return false;
  }
  stream.size = game->size, stream.mtime = mtime;
  bb_gb_digest_begin(&stream.digest, game->size);
  return true;
 }
 if(!session)
  return true;
 /* A file swapped since identification must not run: its fingerprint has to be the one the launch recorded. */
 if(!bb_gb_key_from_bytes(game->data, game->size, key) || strcmp(key, session->id.key) ||
    !bb_gb_storage_key(game->data, game->size, storage, &crc))
  return false;
 /* The files a session reads and writes belong to a digest of all the bytes the core gets, so a file that differs
  * only between the fingerprint windows still has a family of its own. The library key stays the entry's. */
 memcpy(session->id.key, storage, sizeof(session->id.key));
 session->id.crc = crc;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 memcpy(stream.head,game->data,sizeof stream.head);
 stream.have_head=true;
#endif
 return true;
}

static void release_cartridge_stream(void)
{
 stream_close();
}

/* Host-only callers can run the same core without a device stereo presenter. */
bool bb_gb_stereo_environment(unsigned, void *) __attribute__((weak));
void bb_gb_stereo_cadence(bool *) __attribute__((weak));

static bool frontend_environment(unsigned cmd, void *data)
{
 return bb_gb_stereo_environment && bb_gb_stereo_environment(cmd, data);
}

static void before_frame(bool *skip)
{
 if(bb_gb_stereo_cadence)
  bb_gb_stereo_cadence(skip);
}

static const bb_retro_ext extension = {
 .environment = frontend_environment, .before_frame = before_frame,
 .stream_size = stream_size, .prepare = prepare, .release = release_cartridge_stream, .rtc_size = rtc_size, .rtc_get = rtc_get, .rtc_set = rtc_set,
 .state_size_growth = BB_GB_STATE_GROWTH
};

/* The Gray look: white is white (the core's own palettes give its green channel only five bits, so their white is
 * 255,251,255 on the panel). The core reads this file whenever its options change, also in a running game. */
static const char gray_palette[] =
 "[Gray]\nBackground0=16777215\nBackground1=11184810\nBackground2=5592405\nBackground3=0\n"
 "Sprite%2010=16777215\nSprite%2011=11184810\nSprite%2012=5592405\nSprite%2013=0\n"
 "Sprite%2020=16777215\nSprite%2021=11184810\nSprite%2022=5592405\nSprite%2023=0\n";

const char *bb_gb_retro_gray_text(void)
{
 return gray_palette;
}

bool bb_gb_retro_gray_file(const char *system_dir)
{
 char path[512];
 if(!system_dir || snprintf(path, sizeof(path), "%s/palettes/default.pal", system_dir) >= (int)sizeof(path))
  return false;
 char dir[512];
 snprintf(dir, sizeof(dir), "%s", system_dir);
 mkdir(dir, 0777);
 snprintf(dir, sizeof(dir), "%s/palettes", system_dir);
 mkdir(dir, 0777);
 FILE *f = fopen(path, "rb");
 if(f) {   /* already the right file: no write */
  char have[sizeof(gray_palette) + 1];
  size_t n = fread(have, 1, sizeof(have), f);
  fclose(f);
  if(n == sizeof(gray_palette) - 1 && !memcmp(have, gray_palette, n))
   return true;
 }
 f = fopen(path, "wb");
 if(!f)
  return false;
 size_t put = fwrite(gray_palette, 1, sizeof(gray_palette) - 1, f);
 return fclose(f) == 0 && put == sizeof(gray_palette) - 1;
}

void bb_gb_retro_config(bb_retro_desc *desc, const bb_retro_core *core)
{
 gambatte = core;
 desc->core = core;
 desc->ext = &extension;
 desc->variables = options[0];
 desc->max_width = 160;
 desc->max_height = 144;
 desc->fps_num = 4194304;
 desc->fps_den = 70224;
}

const char *bb_gb_source_label(const char *profile_source)
{
 if(!profile_source)
  return "";
 return strstr(profile_source, "This game") ? "This game" : strstr(profile_source, "System defaults") ? "System" : "Default";
}

/* The look the core reads: one table the session keeps, so a change made while the game is paused reaches the core
 * (the runner then tells it the options changed). */
static struct retro_variable look[sizeof(options[0]) / sizeof(options[0][0])];

void bb_gb_retro_look(unsigned palette)
{
 memcpy(look, options[palette < BB_GB_PALETTES ? palette : 0], sizeof(look));
}

/* A Game Boy Color cartridge has no Palette: its setting never reaches the core. */
void bb_gb_retro_apply(bool color_game, unsigned palette)
{
 if(!color_game)
  bb_gb_retro_look(palette);
}

void bb_gb_retro_palette(bb_retro_desc *desc, unsigned palette)
{
 bb_gb_retro_look(palette);
 desc->variables = look;
}
