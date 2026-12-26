/* Game Boy cartridge identity: cheap listing, damaged and unsupported files, and the bytes the core really gets. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utime.h>
#include <zlib.h>
#include "../common/cart_unpacks.h"

static unsigned long bytes_read;
static size_t counted_fread(void *p, size_t size, size_t n, FILE *f)
{
 size_t got = fread(p, size, n, f);
 bytes_read += got * size;
 return got;
}
#define fread counted_fread
#include "../../systems/gb/gb_cart.c"
#undef fread
static size_t body_bytes;
static ssize_t counted_read(int fd,void *p,size_t n)
{
 ssize_t got=read(fd,p,n);
 if(got>0)body_bytes+=(size_t)got;
 return got;
}
#define read counted_read
#include "../../systems/gb/gb_retro.c"
#undef read

static int by_crc(const void *l, const void *r)
{
 const uint32_t *p = l, *q = r;
 return *p < *q ? -1 : *p > *q;
}

static bool cancel_now(void *arg)
{
 (void)arg;
 return true;
}

static unsigned char *make_rom(size_t size, unsigned char type, unsigned char code)
{
 unsigned char *rom = calloc(1, size);
 assert(rom);
 for(size_t i = 0x150; i < size; ++i)
  rom[i] = (unsigned char)(i * 2654435761u >> 13);
 memcpy(rom + 0x134, "BB TEST", 7);
 rom[0x147] = type;
 rom[0x148] = code;
 unsigned char sum = 0;
 for(unsigned i = 0x134; i < 0x14d; ++i)
  sum = (unsigned char)(sum - rom[i] - 1);
 rom[0x14d] = sum;
 return rom;
}

static void write_file(const char *path, const unsigned char *rom, size_t size)
{
 FILE *f = fopen(path, "wb");
 assert(f && fwrite(rom, 1, size, f) == size);
 fclose(f);
}

static bb_probe_result probe(const char *path, size_t size, bb_entry *entry)
{
 FILE *f = fopen(path, "rb");
 unsigned char head[BB_GB_HEADER_SIZE] = {0};
 assert(f);
 size_t n = fread(head, 1, sizeof(head), f);
 fclose(f);
 bb_probe_input in = {.path = path, .head = head, .head_len = n, .size = size, .name = "game.gbc"};
 memset(entry, 0, sizeof(*entry));
 return bb_gb_probe(&in, entry);
}

static bool cancel_second(void *arg)
{
 return ++*(unsigned *)arg==2;
}

static void plain_starts(unsigned code)
{
 const size_t size=32768u<<code;
 const char *path="First Play [Rev A].gb";
 unsigned char *rom=make_rom(size,0x1b,code),*data=malloc(size),head[512];
 char error[96],previous[BB_KEY_LEN],listed[BB_KEY_LEN];
 struct utimbuf stamp={1700000000,1700000000};
 for(int i=0;i<2;i++){
  write_file(path,rom,size);
  assert(!utime(path,&stamp));
  bytes_read=body_bytes=0;
  bb_launch launch={.path=path};
  assert(bb_gb_identify(path,NULL,&launch.id,error,sizeof error));
  if(i)assert(!strcmp(listed,launch.id.key));
  strcpy(listed,launch.id.key);
  bb_gb_retro_session(&launch);
  struct retro_game_info game={.path=path,.size=size};
  assert(prepare(&game) && bb_gb_core_head(head,sizeof head) && bb_gb_core_body(data,size));
  assert(body_bytes==size+HEAD_BYTES && bytes_read<16384 && !memcmp(data,rom,size));
  assert(launch.id.crc==crc32(0,rom,size));
  if(i)assert(strcmp(previous,launch.id.key));
  strcpy(previous,launch.id.key);
  release_cartridge_stream();
  bb_gb_retro_session(NULL);
  rom[size/2+1000]^=1; /* same date, size and samples, different save family */
 }
 free(data);
 free(rom);
}

static void archive_tests(const char *dir)
{
 char cwd[1024];
 assert(getcwd(cwd,sizeof cwd) && !chdir(dir));
 const char *raw="Game [USA].gb",*zip="Game [USA].zip",*other="Other [Rev 1].zip";
 bb_content_id original,copy,different;
 char error[96],a[BB_KEY_LEN],b[BB_KEY_LEN],c[BB_KEY_LEN];
 uint32_t ca,cb,cc;
 const char *same="Same [USA].zip";
 bb_entry probe_entry;
 assert(probe("Odd [USA].gb",0,&probe_entry)==BB_PROBE_NO);
 assert(probe("Odd [USA].zip",0,&probe_entry)==BB_PROBE_NO);
 assert(probe(same,0,&probe_entry)==BB_PROBE_YES && !full_reads);
 assert(bb_gb_identify(same,NULL,&copy,error,sizeof error));
 assert(bb_gb_storage_key_path(same,b,&cb,NULL,NULL));
 assert(bb_gb_home_key(same,a,&ca,NULL,NULL) && !strcmp(a,b) && full_reads==1);
 assert(bb_forwarder_cart_gb(same,&copy,NULL) && full_reads==1);
 replace_same_stamp(same);
 assert(bb_gb_storage_key_path(same,c,&cc,NULL,NULL) && strcmp(b,c) && full_reads==2);
 assert(bb_gb_identify(same,NULL,&different,error,sizeof error) && !strcmp(copy.key,different.key));
 assert(bb_gb_identify(raw,NULL,&original,error,sizeof error));
 assert(bb_gb_identify(zip,NULL,&copy,error,sizeof error));
 assert(bb_gb_identify(other,NULL,&different,error,sizeof error));
 assert(!strcmp(original.key,copy.key) && strcmp(original.key,different.key));
 assert(bb_gb_storage_key_path(raw,a,&ca,NULL,NULL));
 assert(bb_gb_storage_key_path(zip,b,&cb,NULL,NULL));
 assert(bb_gb_storage_key_path(other,c,&cc,NULL,NULL));
 assert(!strcmp(a,b) && ca==cb && strcmp(a,c) && ca!=cc);
 assert(bb_gb_home_key(zip,b,&cb,NULL,NULL) && !strcmp(a,b) && ca==cb);
 bb_entry plain,packed;
 assert(probe(raw,0,&plain)==BB_PROBE_YES && probe(zip,0,&packed)==BB_PROBE_YES);
 assert(strcmp(plain.key,packed.key) && !strncmp(packed.key,"GB-LIST-",8));
 assert(!bb_gb_path_is_color("Misnamed.zip"));
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bb_gb_caption disk,member;
 char sampled[BB_KEY_LEN];
 assert(bb_gb_sample(raw,&original,&disk));
 assert(bb_gb_home_keys(zip,b,&cb,sampled,&member,NULL,NULL));
 assert(!strcmp(original.key,sampled) && !strcmp(disk.title,member.title) && disk.color==member.color);
 assert(!strcmp(a,b) && ca==cb);
#endif
 const char *invalid[]={"Empty.zip","Notes.zip","Several.zip","Truncated.zip","Encrypted.zip",
                        "Oversized.zip","gba.zip","nes.zip"};
 bb_entry e;
 for(unsigned i=0;i<sizeof invalid/sizeof *invalid;i++){
  assert(probe(invalid[i],0,&e)==BB_PROBE_NO);
  assert(!bb_gb_identify(invalid[i],NULL,&copy,error,sizeof error));
 }
 assert(!bb_gb_identify("Corrupt.zip",NULL,&copy,error,sizeof error));
 assert(!bb_gb_storage_key_path("Corrupt.zip",b,&cb,NULL,NULL));
 unsigned checks=0;
 assert(!bb_gb_storage_key_path("Color [USA].ZIP",b,&cb,cancel_second,&checks) && checks==2);
 checks=0;
 bb_forwarder_poll poll={cancel_second,&checks};
 assert(!bb_forwarder_cart_gb("Color [USA].ZIP",&copy,&poll) && checks==2);
 assert(bb_forwarder_cart_gb(zip,&copy,NULL) && !strcmp(copy.key,original.key));
 assert(bb_forwarder_cart_gb(raw,&copy,NULL) && !strcmp(copy.key,original.key));
 checks=0;
 assert(!bb_gb_home_key("Color [USA].ZIP",b,&cb,cancel_second,&checks) && checks==2);
 for(int color=0;color<2;color++){
  const char *path=color?"Color [USA].ZIP":zip;
  assert(probe(path,0,&e)==BB_PROBE_YES && !strcmp(e.title,"Inner [USA]"));
  assert(bb_gb_path_is_color(path)==!!color);
  size_t arena;
  assert(bb_gb_arena_bytes(path,&arena));
  if(color)assert(arena==9060352);
  bb_launch launch={.path=path};
  assert(bb_gb_identify(other,NULL,&different,error,sizeof error)); /* evict for a cold start */
  unsigned before=full_reads;
  assert(bb_gb_identify(path,&e,&launch.id,error,sizeof error));
  bb_gb_retro_session(&launch);
  struct retro_game_info game={.path=path,.size=stream_size(path)};
  assert(game.size==(color?8388608:32768) && prepare(&game));
  uint8_t head[512],*data=malloc(game.size);
  assert(data && bb_gb_core_head(head,sizeof head) && bb_gb_core_body(data,game.size));
  assert(full_reads==before+2);
  assert(!memcmp(data,head,sizeof head) && bb_gb_storage_key(data,game.size,b,&cb));
  assert(!strcmp(launch.id.key,b) && launch.id.crc==cb);
  if(!color)assert(!strcmp(launch.id.key,a) && launch.id.crc==ca);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  bb_gb_caption caption;
  assert(bb_gb_loaded_caption(&caption) && caption.color==!!color && !strcmp(caption.title,"BB-TEST"));
#endif
  free(data);
  release_cartridge_stream();
  bb_gb_retro_session(NULL);
 }
 plain_starts(0);plain_starts(6);plain_starts(8);
 assert(!chdir(cwd));
}

int main(int argc, char **argv)
{
 {
  /* The dev remote's arena_extra=<MiB> load option: 1..1024 MiB, digits only; nothing else is that option. */
  size_t extra = 0;
  assert(bb_gb_arena_extra_option("arena_extra=64", &extra) && extra == 64u << 20);
  assert(bb_gb_arena_extra_option("arena_extra=1024", &extra) && extra == 1024u << 20);
  assert(!bb_gb_arena_extra_option("arena_extra=0", &extra) && !bb_gb_arena_extra_option("arena_extra=1025", &extra));
  assert(!bb_gb_arena_extra_option("arena_extra=", &extra) && !bb_gb_arena_extra_option("arena_extra=12x", &extra));
  assert(!bb_gb_arena_extra_option("arena_extra=99999999999999999999", &extra) && !bb_gb_arena_extra_option("arena=64", &extra));
  assert(!bb_gb_arena_extra_option(NULL, &extra));
 }

 assert(argc == 2);
 archive_tests(argv[1]);
 char a[512], b[512];
 snprintf(a, sizeof(a), "%s/a.gb", argv[1]);
 snprintf(b, sizeof(b), "%s/b.gb", argv[1]);
 const size_t mib2 = 2 * 1024 * 1024;
 bb_entry ea, eb;

 /* Listing and identifying read a few kilobytes of a 2 MiB cartridge, not the file. */
 unsigned char *rom = make_rom(mib2, 0x1b, 6);
 write_file(a, rom, mib2);
 bytes_read = 0;
 assert(probe(a, mib2, &ea) == BB_PROBE_YES);
 bb_content_id id = {0};
 char error[96];
 assert(bb_gb_identify(a, &ea, &id, error, sizeof(error)) && !strcmp(id.key, ea.key));
 assert(bytes_read < 16 * 1024);
 assert(!strcmp(ea.title, "game") && id.crc == 0);

 /* The palette setting belongs to original Game Boy cartridges: the header's color flag (0x143) tells them apart. */
 {
  char mono[512], color[512], only[512];
  snprintf(mono, sizeof(mono), "%s/mono.gb", argv[1]);
  snprintf(color, sizeof(color), "%s/color.gbc", argv[1]);
  snprintf(only, sizeof(only), "%s/only.gbc", argv[1]);
  unsigned char *small = make_rom(32 * 1024, 0, 0);
  write_file(mono, small, 32 * 1024);
  small[0x143] = 0x80;   /* color-enhanced: runs in color */
  write_file(color, small, 32 * 1024);
  small[0x143] = 0xC0;   /* color only */
  write_file(only, small, 32 * 1024);
  free(small);
  assert(!bb_gb_path_is_color(mono) && bb_gb_path_is_color(color) && bb_gb_path_is_color(only));
  assert(!bb_gb_path_is_color(NULL) && !bb_gb_path_is_color("/nonexistent/x.gb"));
 }

 /* A change inside a sampled window is a different cartridge; the bytes in memory give the same key. */
 char memkey[BB_KEY_LEN];
 assert(bb_gb_key_from_bytes(rom, mib2, memkey) && !strcmp(memkey, ea.key));
 rom[mib2 - 5] ^= 0x55;
 write_file(b, rom, mib2);
 assert(probe(b, mib2, &eb) == BB_PROBE_YES && strcmp(eb.key, ea.key));
 rom[mib2 - 5] ^= 0x55;
 /* Between the windows nothing changes the key; the full-content CRC the runner records still tells them apart. */
 unsigned char *edited = malloc(mib2);
 memcpy(edited, rom, mib2);
 edited[mib2 / 2 + 1000] ^= 0x01;
 char editedkey[BB_KEY_LEN];
 assert(bb_gb_key_from_bytes(edited, mib2, editedkey) && !strcmp(editedkey, ea.key));

 /* The runner's check: the bytes the core runs must match the identified file; their digest becomes the key of
  * the files the session reads and writes, and their full CRC the identity of its states. */
 bb_launch launch = {0};
 memcpy(launch.id.key, ea.key, sizeof(ea.key));
 bb_retro_desc desc = {0};
 static const bb_retro_core core = {0};
 bb_gb_retro_config(&desc, &core);
 struct retro_game_info game = {.path = a, .data = rom, .size = mib2};
 bb_gb_retro_session(&launch);
 assert(desc.ext->prepare(&game) && launch.id.crc == crc32(crc32(0, NULL, 0), rom, (uInt)mib2) && launch.id.crc == bb_gb_crc32(0, rom, mib2));
 char family_a[BB_KEY_LEN];
 memcpy(family_a, launch.id.key, sizeof(family_a));
 assert(!strncmp(family_a, "GB3-", 4) && strcmp(family_a, ea.key));
 uint32_t original = launch.id.crc;
 /* Identified as A, replaced by a file that differs only between the windows: same listing key, so the launch
  * accepts it, but its battery, clock and states are a family of their own and never A's. */
 memcpy(launch.id.key, ea.key, sizeof(ea.key));
 game.data = edited;
 assert(desc.ext->prepare(&game) && launch.id.crc != original && strcmp(launch.id.key, family_a));
 char family_b[BB_KEY_LEN];
 memcpy(family_b, launch.id.key, sizeof(family_b));
 /* The same bytes always give the same family, from any file name or folder. */
 memcpy(launch.id.key, ea.key, sizeof(ea.key));
 game.data = rom;
 assert(desc.ext->prepare(&game) && !strcmp(launch.id.key, family_a) && strcmp(family_a, family_b));
 /* Every single-byte change of a 2 MiB image changes the family (sampled windows or not). */
 for(unsigned i = 0; i < 64; ++i) {
  size_t at = (size_t)i * 32771 % mib2;
  memcpy(edited, rom, mib2);
  edited[at] ^= 0x80;
  char k[BB_KEY_LEN];
  assert(bb_gb_storage_key(edited, mib2, k, NULL) && strcmp(k, family_a));
 }
 memcpy(launch.id.key, ea.key, sizeof(ea.key));
 memcpy(edited, rom, mib2);
 edited[mib2 - 3] ^= 0x10;
 game.data = edited;
 assert(!desc.ext->prepare(&game));                               /* swapped inside a window since identification: refused */
 game.size = mib2 - 16 * 1024;
 game.data = rom;
 assert(!desc.ext->prepare(&game));
 bb_gb_retro_session(NULL);
 assert(desc.ext->prepare(&game));                                /* no session (tests): no check */
 /* Home's Continue lookup remembers a file's family with its size, time and listing key (a hint: the launch decides). */
 {
  char ka[BB_KEY_LEN], kb[BB_KEY_LEN], got[BB_KEY_LEN];
  uint32_t ca, cb, cg;
  unsigned char *between = malloc(mib2);   /* between between the windows: the listing key stays */
  assert(between);
  memcpy(between, rom, mib2);
  between[mib2 / 2 + 1000] ^= 0x01;
  assert(bb_gb_storage_key(rom, mib2, ka, &ca) && bb_gb_storage_key(between, mib2, kb, &cb) && strcmp(ka, kb) && bb_gb_key_from_bytes(between, mib2, got) && !strcmp(got, ea.key));
  write_file(a, rom, mib2);
  assert(bb_gb_home_key(a, got, &cg, NULL, NULL) && !strcmp(got, ka) && cg == ca);
  bytes_read = 0;
  assert(bb_gb_home_key(a, got, &cg, NULL, NULL) && !strcmp(got, ka) && bytes_read < 16 * 1024);   /* remembered: no second full read */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  bb_gb_caption disk, core;
  char sampled[BB_KEY_LEN];
  assert(bb_gb_home_keys(a,got,&cg,sampled,&disk,NULL,NULL));
  assert(!strcmp(got,ka) && !strcmp(sampled,ea.key));
  bb_gb_caption_read(rom,&core);
  assert(!strcmp(disk.title,core.title) && disk.color==core.color);
  uint8_t color_header[0x150]={0};
  memcpy(color_header+0x134,"  tEtRiS / DX",13);
  color_header[0x143]=0x80;
  bb_gb_caption_read(color_header,&disk);
  assert(disk.color && !strcmp(disk.title,"TETRIS-DX"));
#endif
  /* Replaced by a file of the same size (between between the windows, so the same listing key) and a later time:
   * the stamp differs, so it is hashed again and Home no longer offers the other file's Continue. */
  struct utimbuf old = {1000000000, 1000000000}, later = {1000000100, 1000000100};
  write_file(a, rom, mib2);
  assert(!utime(a, &old) && bb_gb_home_key(a, got, &cg, NULL, NULL) && !strcmp(got, ka));
  write_file(a, between, mib2);
  assert(!utime(a, &later) && bb_gb_home_key(a, got, &cg, NULL, NULL) && !strcmp(got, kb) && cg == cb);
  /* A file replaced while the game ran: the runner remembers the stamp read BEFORE it hashed, so the digest of the
   * old bytes is never paired with the new file's time. */
  write_file(a, rom, mib2);
  assert(!utime(a, &old));
  bb_gb_stamp before;
  assert(bb_gb_stamp_read(a, &before));
  bb_gb_home_remember(a, &before, ea.key, ka, ca);
  write_file(a, between, mib2);                                    /* replaced during the session, even the same size */
  assert(!utime(a, &later) && bb_gb_home_key(a, got, &cg, NULL, NULL) && !strcmp(got, kb));
  /* The stated limit: the same size, time and listing key keeps the old answer. Home's tile is then a hint, and
   * the runner hashing the bytes it runs (gb_retro.c prepare) is what chooses the files; see the conformance test. */
  write_file(a, rom, mib2);
  assert(!utime(a, &old) && bb_gb_home_key(a, got, &cg, NULL, NULL) && !strcmp(got, ka));
  write_file(a, between, mib2);
  assert(!utime(a, &old) && bb_gb_home_key(a, got, &cg, NULL, NULL) && !strcmp(got, ka));
  assert(bb_gb_storage_key_path(a, got, &cg, NULL, NULL) && !strcmp(got, kb));
  free(between);
 }
 free(edited);
 free(rom);

 /* The title of a running game is its file's name, never one remembered for an earlier file at that path. */
 {
  char t[64];
  bb_gb_title_from_path("sdmc:/roms/gb/Tetris (World) (Rev 1).gb", t, sizeof(t));
  assert(!strcmp(t, "Tetris (World) (Rev 1)"));
  bb_gb_title_from_path("Pokemon.gbc", t, sizeof(t));
  assert(!strcmp(t, "Pokemon"));
  bb_gb_title_from_path("/x/no-extension", t, 8);
  assert(!strcmp(t, "no-exte"));
 }

 /* The family key holds the whole 128-bit digest. Two cartridges with the very same CRC-32 (a birthday search over a
  * 8-byte tail) share their first 31 key bits under any scheme that keeps only the CRC; theirs still differ. */
 {
  enum { N = 32 * 1024, TAILS = 300000 };
  unsigned char *x = make_rom(N, 0x00, 0), *y = make_rom(N, 0x00, 0);
  uint32_t prefix = bb_gb_crc32(0, x, N - 8);
  struct { uint32_t crc; uint32_t tail[2]; } *found = malloc(sizeof(*found) * TAILS);
  assert(found);
  for(uint32_t t = 0; t < TAILS; ++t) {
   found[t].tail[0] = t, found[t].tail[1] = t * 2654435761u;
   found[t].crc = bb_gb_crc32(prefix, found[t].tail, 8);
  }
  qsort(found, TAILS, sizeof(*found), by_crc);
  size_t at = 0;
  while(at + 1 < TAILS && found[at].crc != found[at + 1].crc)
   ++at;
  assert(at + 1 < TAILS && memcmp(found[at].tail, found[at + 1].tail, 8));   /* a same-CRC pair exists in this range */
  memcpy(x + N - 8, found[at].tail, 8);
  memcpy(y + N - 8, found[at + 1].tail, 8);
  char kx[BB_KEY_LEN], ky[BB_KEY_LEN];
  uint32_t cx, cy;
  assert(bb_gb_storage_key(x, N, kx, &cx) && bb_gb_storage_key(y, N, ky, &cy));
  assert(cx == cy && strcmp(kx, ky));                 /* same CRC-32, still different families */
  assert(strlen(kx) == 30 && !strncmp(kx, "GB3-", 4) && strcmp(kx + 4, ky + 4));
  /* Home's lookup hashes the file in chunks: the runner's key from the same bytes, and nothing when cancelled. */
  write_file(a, x, N);
  char kp[BB_KEY_LEN];
  uint32_t cp = 0;
  assert(bb_gb_storage_key_path(a, kp, &cp, NULL, NULL) && !strcmp(kp, kx) && cp == cx);
  write_file(a, y, N);
  assert(bb_gb_storage_key_path(a, kp, &cp, NULL, NULL) && !strcmp(kp, ky));
  assert(!bb_gb_storage_key_path(a, kp, &cp, cancel_now, NULL));
  free(found);
  free(x);
  free(y);
 }

 /* A 32 KiB cartridge cut to 16 KiB is damaged, a smaller-than-declared dump is refused, a larger one is fine. */
 rom = make_rom(32 * 1024, 0x00, 0);
 write_file(a, rom, 16 * 1024);
 assert(probe(a, 16 * 1024, &ea) == BB_PROBE_NO);
 write_file(a, rom, 32 * 1024);
 assert(probe(a, 32 * 1024, &ea) == BB_PROBE_YES);
 free(rom);
 rom = make_rom(64 * 1024, 0x00, 0);
 write_file(a, rom, 64 * 1024);
 assert(probe(a, 64 * 1024, &ea) == BB_PROBE_YES);
 free(rom);

 /* Mappers the core does not run are not listed or started (MBC6, MBC7, Pocket Camera, TAMA5, MMM01, MBC4). */
 static const unsigned char unsupported[] = {0x0b, 0x15, 0x20, 0x22, 0xfc, 0xfd};
 for(unsigned i = 0; i < sizeof(unsupported); ++i) {
  rom = make_rom(32 * 1024, unsupported[i], 0);
  write_file(a, rom, 32 * 1024);
  assert(probe(a, 32 * 1024, &ea) == BB_PROBE_NO);
  free(rom);
 }
 static const unsigned char supported[] = {0x00, 0x01, 0x03, 0x06, 0x0f, 0x10, 0x13, 0x19, 0x1e, 0xfe, 0xff};
 for(unsigned i = 0; i < sizeof(supported); ++i) {
  rom = make_rom(32 * 1024, supported[i], 0);
  write_file(a, rom, 32 * 1024);
  assert(probe(a, 32 * 1024, &ea) == BB_PROBE_YES);
  free(rom);
 }
 /* Why a file does not start (draft wording): unsupported hardware and a cut file say so; anything else, nothing. */
 {
  static const char hardware[] = "This cartridge uses hardware BreadBox doesn't support yet.";
  static const char cut[] = "This file is shorter than the game says. It may be damaged.";
  rom = make_rom(32 * 1024, 0x22, 0);                                   /* MBC7 */
  write_file(a, rom, 32 * 1024);
  assert(bb_gb_refusal(a) && !strcmp(bb_gb_refusal(a), hardware));
  char upper[512];
  snprintf(upper, sizeof(upper), "%s/UPPER.GB", argv[1]);
  write_file(upper, rom, 32 * 1024);
  assert(bb_gb_refusal(upper) && !strcmp(bb_gb_refusal(upper), hardware));   /* the registry matches suffixes in any case */
  free(rom);
  rom = make_rom(64 * 1024, 0x00, 1);                                   /* declares 64 KiB */
  write_file(a, rom, 64 * 1024);
  assert(!bb_gb_refusal(a));                                            /* a good file: no reason */
  write_file(a, rom, 20000);
  assert(bb_gb_refusal(a) && !strcmp(bb_gb_refusal(a), cut));           /* cut, not a whole number of banks */
  write_file(a, rom, 32 * 1024);
  assert(bb_gb_refusal(a) && !strcmp(bb_gb_refusal(a), cut));
  rom[0x14d] ^= 0xff;                                                   /* a header the checksum rejects: no claim */
  write_file(a, rom, 64 * 1024);
  assert(!bb_gb_refusal(a));
  free(rom);
  write_file(a, (const unsigned char *)"short", 5);
  assert(!bb_gb_refusal(a) && !bb_gb_refusal("/no/such/file.gb") && !bb_gb_refusal(NULL));
  char other[512];
  snprintf(other, sizeof(other), "%s/c.gba", argv[1]);
  rom = make_rom(32 * 1024, 0x22, 0);
  write_file(other, rom, 32 * 1024);
  assert(!bb_gb_refusal(other));                                        /* only Game Boy names */
  free(rom);
  assert(!strcmp(bb_gb_source_label("Source: This game"), "This game") && !strcmp(bb_gb_source_label("Source: System defaults"), "System") &&
         !strcmp(bb_gb_source_label("Source: Built-in default"), "Default") && !strcmp(bb_gb_source_label(NULL), ""));
 }
 puts("Game Boy cartridge identity PASS");
 return 0;
}
