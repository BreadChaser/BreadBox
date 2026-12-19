#if !defined(BB_USE_FOLDERS_MODULE) || !BB_NEW_GAME_FOLDERS
/* Preserve old experimental saves under the cartridge's headerless key. GPL-2.0-or-later. */
#include "nes_progress.h"
#include "bb_paths.h"
#include "bb_slots.h"
#include "bb_state_disk.h"
#include "cold_code.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>

#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT;
#endif

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

static const char state_dir[] = BBP_OLD_STATES("nes");
static const char default_save_dir[] = BBP_OLD_SAVES("nes");

static void receipt(char path[SAFE_PATH_CAP], const bb_content_id *legacy)
{
 BBP_FORMAT_LOOSE_PROGRESS(path, SAFE_PATH_CAP, state_dir, legacy->key, ".imported");
}

bool bb_nes_progress_imported(const bb_content_id *legacy)
{
 char path[SAFE_PATH_CAP];
 receipt(path, legacy);
 long size = 0;
 return safe_name(path, &size) == SAFE_NAME_PRESENT && size == 1;
}

static bool find_family(const char *dir, const char *key, const char *extension, bool *found)
{
 DIR *d = opendir(dir);
 if(!d) return errno == ENOENT;
 size_t n = strlen(key), suffix = strlen(extension);
 struct dirent *item;
 errno = 0;
 while((item = readdir(d))) {
  if(!strncmp(item->d_name, key, n) && !strncmp(item->d_name + n, extension, suffix)) {
   *found = true;
   break;
  }
 }
 bool ok = !errno;
 return !closedir(d) && ok;
}

static bool publish(const char *path, const void *data, size_t bytes)
{
 char stage[SAFE_PATH_CAP];
 if(snprintf(stage, sizeof(stage), "%s.import", path) >= (int)sizeof(stage)) return false;
 return safe_publish_fresh(path, stage, data, bytes, NULL, 0);
}

static bool rewrite_state(void *data, size_t size, uint32_t old_crc, uint32_t new_crc)
{
 bb_state_header *h = data;
 if(size < sizeof(*h) || memcmp(h->magic,"BBSTATE1",8) || h->version != 1 ||
    h->identity != old_crc || h->content_bytes || !h->bytes || h->bytes != size - sizeof(*h) ||
    h->crc != crc32(0,(const Bytef *)(h+1),h->bytes))
  return false;
 h->identity = new_crc;
 return true;
}

BB_MENU_CODE static bool sidecar_matching(const char *dst, const char *src, bool picture, uint32_t crc)
{
 char target[SAFE_PATH_CAP], source[SAFE_PATH_CAP];
 const char *ext=picture?".thm":".time";
 long size;
 if(snprintf(target,sizeof(target),"%s%s",dst,ext) >= (int)sizeof(target) ||
    snprintf(source,sizeof(source),"%s%s",src,ext) >= (int)sizeof(source) ||
    safe_name(target,NULL) != SAFE_NAME_ABSENT || safe_name(source,&size) != SAFE_NAME_PRESENT ||
    (picture ? size < 24 || size > 32+256*240*2 : size != 8)) return false;
 safe_format_t fmt = {.size = (size_t)size};
 uint8_t *data = safe_load(source, &fmt, (1u<<SAFE_BACKUP)|(1u<<SAFE_TEMP), NULL);
 if(!data) return false;
 uint32_t found;
 memcpy(&found,data+(picture?8:0),sizeof(found));
 bool done=found==crc && (!picture || !memcmp(data,"BBTHUMB1",8)) && publish(target,data,(size_t)size);
 safe_release(data);
 return done;
}

static bool import_file(const char *dir, const char *ext, const bb_content_id *cart,
                        const bb_content_id *legacy, bool state)
{
 char from[SAFE_PATH_CAP], to[SAFE_PATH_CAP], source[SAFE_PATH_CAP];
 if(BBP_FORMAT_LOOSE_PROGRESS(from,sizeof(from),dir,legacy->key,ext) >= (int)sizeof(from) ||
    BBP_FORMAT_LOOSE_PROGRESS(to,sizeof(to),dir,cart->key,ext) >= (int)sizeof(to)) return false;
 unsigned present;
 safe_name_t known = safe_candidates(to,&present);
 if(known != SAFE_NAME_ABSENT) return known == SAFE_NAME_PRESENT;
 known = safe_candidates(from,&present);
 if(known != SAFE_NAME_PRESENT) return known == SAFE_NAME_ABSENT;

 for(safe_source_t copy = SAFE_CURRENT; copy <= SAFE_TEMP; copy++) {
  if(!(present & (1u<<copy)) || !safe_candidate_path(source,from,copy)) continue;
  long size;
  if(safe_name(source,&size) != SAFE_NAME_PRESENT || size <= 0 ||
     (state ? size > 1024*1024 : size != 8192)) continue;
  safe_format_t fmt = {.size = (size_t)size};
  void *data = safe_load(source,&fmt,(1u<<SAFE_BACKUP)|(1u<<SAFE_TEMP),NULL);
  if(!data) continue;
  bool valid = !state || rewrite_state(data,(size_t)size,legacy->crc,cart->crc);
  bool done = valid && publish(to,data,(size_t)size);
  uint32_t crc=done && state?((const bb_state_header *)data)->crc:0;
  safe_release(data);
  if(!valid) continue;
  if(done && state) {
   /* The save service normally attaches metadata to the slot name, even
    * when the best state is its backup. Match each sidecar to the state CRC. */
   for(unsigned pic=0;pic<2;pic++)
    if(!sidecar_matching(to,from,pic!=0,crc) && strcmp(from,source))sidecar_matching(to,source,pic!=0,crc);
  }
  return done;
 }
 return false;
}

bool bb_nes_import_progress(const bb_content_id *cart, const bb_content_id *legacy, const char *save_dir)
{
 if(bb_nes_progress_imported(legacy)) return true;
 const char *saves = save_dir ? save_dir : default_save_dir;
 bool battery = false, states = false;
 if(!find_family(saves,legacy->key,".sav",&battery) ||
    !find_family(state_dir,legacy->key,".state",&states)) return false;
 if(!battery && !states) return true;
 if(battery && !import_file(saves,".sav",cart,legacy,false)) return false;
 if(states) for(unsigned slot = 0; slot <= BB_SLOT_LAST; slot++) {
  char ext[16];
  snprintf(ext,sizeof(ext),".state%u",slot);
  if(!import_file(state_dir,ext,cart,legacy,true)) return false;
 }
 /* Keep the original files. Once imported, removing a new postcard must not bring back the old one. */
 char path[SAFE_PATH_CAP];
 receipt(path, legacy);
 mkdir(BBP_STATES_DIR,0777);
 mkdir(state_dir,0777);
 const uint8_t done = 1;
 return publish(path,&done,sizeof(done));
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static const char nes_system_id[] BB_MENU_CONST = "nes";
static const char nes_system_folder[] BB_MENU_CONST = BBP_SYSTEM_FOLDER_NES;

BB_MENU_CODE static bool nes_owner_valid(const void *data, size_t size)
{
 const bb_nes_owner *o = data;
 return size == sizeof(*o) &&
  !memcmp(o->magic, BB_NES_OWNER_MAGIC, sizeof(o->magic)) &&
  o->crc == crc32(0, o->digest, sizeof(o->digest));
}

typedef enum { CLAIM_UNKNOWN, CLAIM_ABSENT, CLAIM_DAMAGED, CLAIM_OURS, CLAIM_OTHER } nes_claim_state;

BB_MENU_CODE static nes_claim_state read_loose_claim(const char *path, const bb_nes_owner *owner)
{
 unsigned present = 0;
 safe_name_t st = safe_candidates(path, &present);
 if(st == SAFE_NAME_ABSENT) return CLAIM_ABSENT;
 struct stat entry;
 if(st == SAFE_NAME_UNREADABLE || lstat(path, &entry) || !S_ISREG(entry.st_mode)) return CLAIM_UNKNOWN;
 safe_format_t fmt = {.size = sizeof(bb_nes_owner), .deep = nes_owner_valid};
 safe_info_t info = {0};
 bb_nes_owner *rec = safe_load(path, &fmt, (1u << SAFE_BACKUP) | (1u << SAFE_TEMP), &info);
 if(rec && !info.weak) {
  bool match = !memcmp(rec->digest, owner->digest, sizeof(owner->digest));
  safe_release(rec);
  return match ? CLAIM_OURS : CLAIM_OTHER;
 }
 safe_release(rec);
 return info.weak || info.outcome == SAFE_DAMAGED ? CLAIM_DAMAGED : CLAIM_UNKNOWN;
}

BB_MENU_CODE static int nes_folder_claim(const char *cart_key, const bb_nes_owner *owner)
{
 bbp_cartridge_owner check = {owner, sizeof(owner->magic)};
 return bbp_tag_moved_by_other(nes_system_folder, cart_key, bbp_verify_cartridge_owner, &check);
}

/* Whose the released (loose) files of a shared key are: 0 this cartridge's or nobody's yet, 1 another cartridge's
 * (its claim, its folder that took them, or its transaction installing such a folder), -1 unknown. */
BB_MENU_CODE static int nes_loose_state(const char *save_dir, const char *cart_key, const bb_nes_owner *owner)
{
 if(!cart_key || !*cart_key || !owner || !nes_owner_valid(owner, sizeof(*owner))) return -1;
 const char *saves = (save_dir && *save_dir) ? save_dir : default_save_dir;
 char owner_path[SAFE_PATH_CAP];
 if(BBP_FORMAT_LOOSE_PROGRESS(owner_path, sizeof(owner_path), saves, cart_key, ".owner") >= (int)sizeof(owner_path))
  return -1;

 nes_claim_state claim = read_loose_claim(owner_path, owner);
 if(claim == CLAIM_UNKNOWN) return -1;
 /* Our valid claim owns the loose copy even if a different cartridge has a clean move in flight. */
 if(claim == CLAIM_OURS) return 0;
 if(claim == CLAIM_OTHER) return 1;
 /* An unfinished claim proves nothing. A completed move can still establish ownership. */
 return nes_folder_claim(cart_key, owner);
}

BB_MENU_CODE bool bb_nes_loose_owner_ok(const char *save_dir, const char *cart_key, const bb_nes_owner *owner)
{
 return nes_loose_state(save_dir, cart_key, owner) == 0;
}

BB_MENU_CODE bool bb_nes_claim_loose_owner(const char *save_dir, const char *cart_key, const bb_nes_owner *owner)
{
 if(!cart_key || !*cart_key || !owner || !nes_owner_valid(owner, sizeof(*owner))) return false;
 const char *saves = (save_dir && *save_dir) ? save_dir : default_save_dir;
 char owner_path[SAFE_PATH_CAP], stage[SAFE_PATH_CAP];
 if(BBP_FORMAT_LOOSE_PROGRESS(owner_path, sizeof(owner_path), saves, cart_key, ".owner") >= (int)sizeof(owner_path) ||
    snprintf(stage, sizeof(stage), "%s.claim", owner_path) >= (int)sizeof(stage))
  return false;
 nes_claim_state claim = read_loose_claim(owner_path, owner);
 if(claim == CLAIM_OURS) return true;
 if(claim == CLAIM_UNKNOWN || claim == CLAIM_OTHER) return false;
 if(claim == CLAIM_DAMAGED && (nes_folder_claim(cart_key, owner) != 0 || !safe_park(owner_path)))
  return false;
 char dir_buf[SAFE_PATH_CAP];
 if(snprintf(dir_buf, sizeof(dir_buf), "%s", owner_path) < (int)sizeof(dir_buf)) {
  for(char *p = dir_buf; *p; p++) {
   if(*p == '/' && !bbp_root_slash(dir_buf, p)) {
    *p = 0;
    (void)mkdir(dir_buf, 0700);
    *p = '/';
   }
  }
 }
 return safe_publish_fresh(owner_path, stage, owner, sizeof(*owner), NULL, 0);
}

typedef struct {
 bbp_game aliases[2];
 const char *save_dir;
 const char *cart_key;
 const bb_nes_owner *owner;
 bool taken;            /* the shared released files are another cartridge's: this one starts without them */
} nes_legacy_ctx;

/* The released files of a shared key that another cartridge claimed are not this cartridge's progress: it starts
 * a fresh folder without them (told once) and never copies them. */
BB_MENU_CODE static bbp_legacy_result nes_check_legacy(void *ctx)
{
 nes_legacy_ctx *l = ctx;
 bbp_legacy_result r = bbp_legacy_progress(l->aliases, 2);
 l->taken = false;
 if(r != BBP_LEGACY_PRESENT || bbp_legacy_progress(&l->aliases[1], 1) != BBP_LEGACY_CLEAR) return r;
 int state = nes_loose_state(l->save_dir, l->cart_key, l->owner);
 if(state < 0) return BBP_LEGACY_UNREADABLE;
 if(state > 0) { l->taken = true; return BBP_LEGACY_CLEAR; }
 return r;
}

/* The move's claim of the released layout (before its commit, and again after a cut): only while a released battery is
 * there to own, in any copy the released reader loads (current, backup, temp); one it cannot rule out counts. After a
 * Keep, or once the player removed the released battery, the released layout is never written. */
BB_MENU_CODE static bool nes_claim(void *ctx)
{
 const nes_legacy_ctx *l = ctx;
 bbp_game old = {.system = "nes", .key = l->cart_key, .save_dir = l->save_dir};
 char path[512];
 unsigned present = 0;
 if(bbp_path(path, sizeof path, BBP_BATTERY, &old, 0, NULL) <= 0 ||
    safe_candidates(path, &present) == SAFE_NAME_ABSENT) return true;
 return bb_nes_claim_loose_owner(l->save_dir, l->cart_key, l->owner);
}

BB_MENU_CODE static bool nes_move_ok(void *ctx)
{
 const nes_legacy_ctx *l = ctx;
 if(bbp_legacy_progress(&l->aliases[1], 1) != BBP_LEGACY_CLEAR) return false;
 return bb_nes_loose_owner_ok(l->save_dir, l->cart_key, l->owner);
}

typedef struct {
 char owner_hex[65];
 bbp_game game;
 bbp_cartridge_owner check;
 bbm_game move;
 bbp_folder_owner spec;
 nes_legacy_ctx legacy;
} nes_route_state;

BB_MENU_CODE static void build_nes_state(nes_route_state *s, const bb_content_id *cart,
 const bb_content_id *legacy, const char *save_dir, const char *title, const bb_nes_owner *owner)
{
 bbp_owner_hex(owner->digest, s->owner_hex);
 s->game = (bbp_game){.system = nes_system_id, .key = cart->key, .save_dir = save_dir};
 s->check = (bbp_cartridge_owner){owner, sizeof(owner->magic)};
 /* Left in saves/nes on purpose: the owner record and its claim stage (nes_claim); "<file>.import" is the stage of the
  * old-key import (publish), over a name the move carries. */
 static const char *const nes_records[] = {".owner", ".owner.claim", NULL}, *const nes_stages[] = {".import", NULL};
 static const bbm_left_behind nes_left = {.records = nes_records, .stages = nes_stages};
 s->move = (bbm_game){.old = &s->game, .dest_history_key = s->owner_hex, .left_behind = &nes_left};
 s->spec = (bbp_folder_owner){
  .system_folder = nes_system_folder, .title = title, .tag = cart->key,
  .owner_record = owner, .owner_bytes = sizeof(*owner),
  .verify = bbp_verify_cartridge_owner, .context = &s->check,
  .move = &s->move, .move_ok = nes_move_ok, .claim = nes_claim, .old_save_taken = &s->legacy.taken,
  .legacy_check = nes_check_legacy, .legacy_context = &s->legacy
 };
 s->legacy.aliases[0] = s->game;
 s->legacy.aliases[1] = s->game;
 s->legacy.aliases[1].key = legacy ? legacy->key : cart->key;
 s->legacy.save_dir = save_dir;
 s->legacy.cart_key = cart->key;
 s->legacy.owner = owner;
}

BB_MENU_CODE bbp_route_result bb_nes_progress_route(char out[512], const bb_content_id *cart,
 const bb_content_id *legacy, const char *save_dir, const char *title, const bb_nes_owner *owner, bool create)
{
 return bb_nes_progress_route_as(out, cart, legacy, save_dir, title, owner, create, false);
}

BB_MENU_CODE bbp_route_result bb_nes_progress_route_as(char out[512], const bb_content_id *cart,
 const bb_content_id *legacy, const char *save_dir, const char *title, const bb_nes_owner *owner, bool create,
 bool batch)
{
 if(out) out[0] = 0;
 if(!cart || !legacy || !owner) return BBP_ROUTE_BLOCKED;
 nes_route_state s;
 build_nes_state(&s, cart, legacy, save_dir, title ? title : "", owner);
 s.spec.batch = batch;
#if defined(__3DS__) || defined(BB_RESIDENT_MODULE_BUILD) || defined(BB_LAUNCH_PUBLISH_TEST)
 /* A first Play makes the folder on the worker behind the loading card (Cancel works), as GBA does. The route
  * publishes only when it creates and never through this for a batch (bbp_route_locked), so no condition here. */
 s.spec.launch_publish = bbm_publish_empty_wait;
#endif
 bbp_route_result r = bbp_route_game_folder(out, 512, &s.spec, nes_check_legacy, &s.legacy, create);
 if(r == BBP_ROUTE_NEW && create) {
  /* the loose claim finishes the first move only (a cut between its claim and its commit) */
  if(bbp_first_move_complete(out) && !nes_claim(&s.legacy)) {
   out[0] = 0;
   return BBP_ROUTE_BLOCKED;
  }
 } else if(r == BBP_ROUTE_LEGACY) {
  if(!bb_nes_loose_owner_ok(save_dir, cart->key, owner)) return BBP_ROUTE_BLOCKED;   /* out is "" (the route) */
 }
 return r;
}

BB_MENU_CODE int bb_nes_earlier_saves(const bb_content_id *cart, const bb_content_id *legacy,
 const bb_nes_owner *owner, const char *title)
{
 if(!cart || !legacy || !owner) return -1;
 nes_route_state s;
 build_nes_state(&s, cart, legacy, NULL, title ? title : "", owner);
 return bbp_earlier_saves(&s.spec);
}

BB_MENU_CODE bool bb_nes_plan_route(const bb_content_id *cart, const bb_content_id *legacy,
 const char *save_dir, const bb_nes_owner *owner, bb_move_plan *out)
{
 if(out) memset(out, 0, sizeof(*out));
 if(!cart || !legacy || !owner || !out) return false;
 nes_route_state s;
 build_nes_state(&s, cart, legacy, save_dir, "", owner);
 return bbm_plan_route(&s.spec, nes_check_legacy, &s.legacy, out);
}
#endif
#endif
