#include "gba_saveid.h"
#include "gba_save_scan.h"
#include "cold_code.h"
#include "gba_cart.h"
#ifdef __3DS__
#include "gba_cart_vfs.h"
#endif
#include "app_policy.h"
#include "safefile.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <zlib.h>
#include <errno.h>

void gba_saveid_header(const unsigned char h[192], uint32_t crc, char id[GBA_ID_LEN])
{
    char code[5];
    for(unsigned i=0;i<4;i++) {
        unsigned char c=h[0xac+i];
        code[i]=(c>='A'&&c<='Z')||(c>='0'&&c<='9')?c:'_';
    }
    code[4]=0;
    snprintf(id,GBA_ID_LEN,"gba-%s-%08lx",code,(unsigned long)crc);
}
/* The path is short enough for 0.9.4's frontend buffers. The complete
 * digest in the owner record is checked even if its path prefix collides. */
static void digest_key(const unsigned char *digest,char id[GBA_ID_LEN])
{
    static const char alphabet[]="0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    memcpy(id,"gb3-",4);
    for(unsigned i=0;i<19;i++) {
        unsigned bit=i*5;
        unsigned word=(unsigned)digest[bit/8]<<8|digest[bit/8+1];
        id[4+i]=alphabet[(word>>(11-bit%8))&31];
    }
    id[23]=0;
}
void gba_saveid_key(const gba_cart_id *cart,char id[GBA_ID_LEN])
{
    digest_key(cart->digest,id);
}

/* Write authority is used on the main thread only; home/Continue can compute
 * a key independently and never publish a new owner. */
static gba_cart_id opening;
static bool verified;
static bool select_owner(const char *path,char id[GBA_ID_LEN]);
#ifdef __3DS__
static bool launch_decided;
#endif
static char active_path[512],active_key[GBA_ID_LEN];
/* The last completed launch already resolved its receipt and checked its
 * writable owner. Home can reuse that choice after matching the cartridge. */
static char preview_key[GBA_ID_LEN];
static unsigned char preview_digest[GBA_DIGEST_BYTES];
static unsigned preview_busy;
static uint32_t open_crc BB_LATE_BSS;   /* of the cartridge last set up or run */
#ifndef __3DS__
extern bool gba_launch_step(unsigned) __attribute__((weak));
extern void gba_launch_progress_asked(void) __attribute__((weak));
#endif
/* The launch's listing ends (a question, the game's start, the close). The "Preparing" figure does not: after a
 * question the launch goes on (the copy of old saves) and every step draws and answers Close/HOME, so a Close
 * answered inside any question stops the launch at the next step, warm launch or not. */
BB_MENU_CODE void gba_saveid_finish_launch(void)
{
#ifdef __3DS__
    safe_startup_probe(NULL);
    gba_launch_progress_asked();
#else
    if(gba_launch_progress_asked)gba_launch_progress_asked();
#endif
    gba_save_scan_end();
}
/* One step of the launch's "Preparing" figure; false: Close/HOME, stop. */
static BB_MENU_CODE bool launch_step(unsigned at)
{
#ifndef __3DS__
    if(!gba_launch_step)return true;
#endif
    return gba_launch_step(at);
}

void gba_saveid_close(void)
{
    active_path[0]=0;
    verified=false;
    open_crc=0;   /* a game's bytes never name the next game's list */
#ifdef __3DS__
    launch_decided=false;
    gba_saveid_finish_launch();
    gba_launch_progress_end();
    gba_cart_launch_end();
    gba_legacy_library_clear();
#endif
}
static bool key_for(const char *path,gba_cart_id *cart,unsigned char h[192],uint32_t *crc,char id[GBA_ID_LEN])
{
    if(!gba_cart_identify(path,cart))return false;
    digest_key(cart->digest,id);
    memcpy(h,cart->header,192);
    *crc=crc32(0,h,192);
    return true;
}
bool gba_saveid_resolve(const char *path,unsigned char h[192],uint32_t *crc,uint32_t *size,char id[GBA_ID_LEN])
{
#ifdef __3DS__
    verified=gba_cart_launch_pending(path) && gba_cart_launch_identify(path,&opening);
#else
    verified=gba_cart_identify_peer(path,&opening);
#endif
    if(!verified)return false;
    gba_saveid_key(&opening,id);
    memcpy(h,opening.header,sizeof(opening.header));
    *crc=opening.crc;
    *size=opening.size;
#ifdef __3DS__
    /* A downgrade can create a separate family with the same cartridge.
     * Choose it before the runner builds any progress paths. */
    gba_save_scan_begin();
    safe_startup_probe(gba_save_scan_absent);
    select_owner(gba_cart_launch_source(),id);
    gba_legacy_library_clear();
    launch_decided=true;
#endif
    return true;
}
bool gba_saveid_lookup(const char *path,unsigned char h[192],uint32_t *crc,char id[GBA_ID_LEN])
{
    gba_cart_id cart;
    return key_for(path,&cart,h,crc,id) && gba_saveid_preferred(&cart,id);
}
bool gba_saveid_preview(const char *path,unsigned char h[192],uint32_t *crc,char id[GBA_ID_LEN])
{
    gba_cart_id cart;
    if(!gba_cart_cached(path,&cart))return false;
    memcpy(h,cart.header,sizeof(cart.header));
    *crc=crc32(0,h,sizeof(cart.header));
    return gba_saveid_preferred(&cart,id);
}
uint32_t gba_saveid_open_crc(void){return open_crc;}
bool gba_saveid_path(const char *path,char id[GBA_ID_LEN])
{
    if(active_path[0] && !strcmp(active_path,path)) {
        strcpy(id,active_key);
        return true;
    }
    unsigned char h[192];uint32_t crc;
    return gba_saveid_preview(path,h,&crc,id);
}

#define SAVE_DIR APP_SD_ROOT "/saves/gba"
static bool owner_path(char *path,size_t cap,const char *id)
{
    return strlen(id)==GBA_ID_LEN-1 && (!strncmp(id,"gb3-",4) || !strncmp(id,"gb4-",4)) &&
        strspn(id+4,"0123456789ABCDEFGHJKMNPQRSTVWXYZ")==GBA_ID_LEN-5 &&
        snprintf(path,cap,SAVE_DIR "/%s.owner",id)<(int)cap;
}
typedef struct { unsigned char digest[GBA_DIGEST_BYTES]; uint32_t crc; } owner_record;
static bool owner_valid(const void *p)
{
    const owner_record *rec=p;
    return rec->crc==crc32(0,rec->digest,sizeof(rec->digest));
}
static const safe_format_t owner_fmt={.size=sizeof(owner_record),.head=sizeof(owner_record),.valid=owner_valid};
static bool read_current(const char *path, void *data, size_t size, bool *missing)
{
    FILE *f=fopen(path,"rb");
    if(missing)*missing=!f && errno==ENOENT;
    if(!f)return false;
    bool ok=fread(data,1,size,f)==size && fgetc(f)==EOF && !ferror(f);
    return fclose(f)==0 && ok;
}

bool gba_saveid_owner(const char *id,unsigned char *digest)
{
    char path[512],key[GBA_ID_LEN];
    if(!owner_path(path,sizeof(path),id))return false;
    owner_record *rec=safe_load(path,&owner_fmt,0,NULL);
    if(!rec)return false;
    digest_key(rec->digest,key);
    bool ok=!strcmp(id,key) || !strncmp(id,"gb4-",4);
    if(ok)memcpy(digest,rec->digest,sizeof(rec->digest));
    free(rec);
    return ok;
}

const unsigned char *gba_saveid_session_owner(const char *id)
{
    return active_path[0] && !strcmp(id,active_key) ? opening.digest : NULL;
}
/* A first record's private stage: a write cut off by a power cut never reads as the record's own .tmp (a damaged
 * .tmp beside no record stopped every later launch of the game). The import's staging name, nothing new on the card. */
static BB_MENU_CODE bool first_stage(char stage[SAFE_PATH_CAP],const char *path)
{
    return snprintf(stage,SAFE_PATH_CAP,"%s.import-copy.tmp",path)<SAFE_PATH_CAP;
}
/* A first owner record where the launch's listing showed <id>.owner, .bak and .tmp absent: no lookups of them, and
 * no mkdir when the listing opened the folder. Staged, read back, then renamed into place (never over a record). */
static BB_MENU_CODE bool publish_listed_owner(const char *path,const owner_record *record)
{
    const char *dirs[]={APP_SD_ROOT,APP_SD_ROOT "/saves",SAVE_DIR};
    if(!gba_save_scan_folder_listed(SAVE_DIR))
        for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++)
            if(mkdir(dirs[i],0777) && errno!=EEXIST)return false;
    gba_save_scan_changed(path);
    char stage[SAFE_PATH_CAP];
    return first_stage(stage,path) && safe_publish_fresh(path,stage,record,sizeof(*record),NULL,0);
}
/* An owner record's first write cut off (0.9.4, or 0.9.5 before the private stage) left only a damaged .tmp: no
 * record and no .bak, so none ever stood here (a replace keeps one of them). Its bytes go aside as .tmp.bad and the
 * record is written again: it holds the cartridge's own digest, nothing of the player's. */
static BB_MENU_CODE bool first_write_cut(const char *path)
{
    unsigned present;
    char temp[SAFE_PATH_CAP];
    return safe_candidates(path,&present)==SAFE_NAME_PRESENT && present==(1u<<SAFE_TEMP) &&
        safe_candidate_path(temp,path,SAFE_TEMP) && safe_park(temp);
}
static bool ensure_owner(const char *id,const gba_cart_id *cart)
{
    char path[512];
    if(!owner_path(path,sizeof(path),id))return false;
    owner_record record;
    memcpy(record.digest,cart->digest,sizeof(record.digest));
    record.crc=crc32(0,record.digest,sizeof(record.digest));
    if(gba_save_scan_absent(path))return publish_listed_owner(path,&record);
    owner_record current;
    bool missing;
    if(read_current(path,&current,sizeof(current),&missing) && owner_valid(&current))
        return !memcmp(&current,&record,sizeof(record));
    safe_info_t info;
    owner_record *rec=safe_load(path,&owner_fmt,0,&info);
    if(rec) {
        bool same=!memcmp(rec,&record,sizeof(record));
        free(rec);
        return same;
    }
    if(info.outcome!=SAFE_ABSENT && (info.outcome!=SAFE_DAMAGED || !first_write_cut(path)))return false;
    const char *dirs[]={APP_SD_ROOT,APP_SD_ROOT "/saves",SAVE_DIR};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++)
        if(mkdir(dirs[i],0777) && errno!=EEXIST)return false;
    gba_save_scan_changed(path);
    return safe_write(path,&owner_fmt,&record,true) &&
        safe_verify(path,&record,sizeof(record));
}

bool gba_saveid_fork(const gba_cart_id *cart,uint32_t inventory,uint32_t generation,char id[GBA_ID_LEN])
{
    unsigned char key[GBA_DIGEST_BYTES];
    memcpy(key,cart->digest,sizeof(key));
    for(unsigned i=0;i<4;i++) {
        key[i+4]^=(unsigned char)(inventory>>(i*8));
        key[i+8]^=(unsigned char)(generation>>(i*8));
    }
    digest_key(key,id);
    memcpy(id,"gb4-",4);
    return ensure_owner(id,cart);
}

bool gba_saveid_preferred(const gba_cart_id *cart,char id[GBA_ID_LEN])
{
    char preferred[GBA_ID_LEN];
    unsigned char digest[GBA_DIGEST_BYTES];
    gba_saveid_key(cart,id);
    if(gba_legacy_preferred(id,preferred) && strcmp(preferred,id) &&
       gba_saveid_owner(preferred,digest) && !memcmp(digest,cart->digest,sizeof(digest)))
        strcpy(id,preferred);
    return true;
}

void gba_saveid_continue_key(const gba_cart_id *cart, char id[GBA_ID_LEN])
{
    bool found = false;
    if (!__atomic_exchange_n(&preview_busy, 1, __ATOMIC_ACQUIRE)) {
        found = preview_key[0] && !memcmp(preview_digest, cart->digest, sizeof(preview_digest));
        if (found) strcpy(id, preview_key);
        __atomic_store_n(&preview_busy, 0, __ATOMIC_RELEASE);
    }
    if (!found) gba_saveid_preferred(cart, id);
}

typedef struct {
    char path[512];
    gba_cart_id cart;
    uint32_t crc;
} played_cart;

static bool played_valid(const void *data,size_t size)
{
    const played_cart *record=data;
    return size==sizeof(*record) && memchr(record->path,0,sizeof(record->path)) &&
        record->crc==crc32(0,data,offsetof(played_cart,crc));
}

extern bool gba_legacy_import(const char *,const char *,const gba_cart_id *,char *);

static bool adopt_progress(const char *path,const char *id,const gba_cart_id *cart,char picked[GBA_ID_LEN])
{
    played_cart record={0};
    if(strlen(path)>=sizeof(record.path))return false;
    strcpy(record.path,path);
    record.cart=*cart;
    record.crc=crc32(0,(const void *)&record,offsetof(played_cart,crc));
    uint64_t key=UINT64_C(14695981039346656037);
    for(const unsigned char *p=(const void *)path;*p;p++) {
        unsigned char c=*p>='A' && *p<='Z'?*p+'a'-'A':*p;
        key=(key^c)*UINT64_C(1099511628211);
    }
    char file[512];
    snprintf(file,sizeof(file),SAVE_DIR "/%016llx.rom-owner",(unsigned long long)key);
    const safe_format_t fmt={.size=sizeof(record),.deep=played_valid};
    /* The launch's listing showed the record and both recovery names absent: a first launch, with no open of them. */
    bool listed=gba_save_scan_absent(file);
    played_cart current;
    bool missing=listed;
    if(!listed && read_current(file,&current,sizeof(current),&missing) && played_valid(&current,sizeof(current)) &&
       !strcasecmp(current.path,path) && !memcmp(current.cart.digest,cart->digest,sizeof(cart->digest)))
        return gba_legacy_import(path,id,cart,picked);
    /* A complete directory read distinguishes a first launch from an open
     * failure and checks both recovery names without reopening each one. */
    if(listed || (missing && gba_legacy_save_copies_absent(strrchr(file,'/')+1))) {
        if(!gba_legacy_import(path,id,cart,picked))return false;
        /* A question during the import ends the listing: then the name is checked on the card again. */
        char stage[SAFE_PATH_CAP];
        gba_save_scan_changed(file);
        if(!first_stage(stage,file))return true;
        if(listed && gba_save_scan_active())safe_publish_fresh(file,stage,&record,sizeof(record),NULL,0);
        else safe_publish_new(file,stage,&record,sizeof(record),NULL,0);
        return true;
    }
    safe_info_t info;
    played_cart *old=safe_load(file,&fmt,0,&info);
    bool known=old && !info.weak && !strcasecmp(old->path,record.path);
    bool same=known && !memcmp(old->cart.digest,cart->digest,sizeof(cart->digest));
    /* A new revision at the same path carries the old progress over (gba_legacy_replace applies the adoption rule). */
    bool carries=known && !same && !memcmp(old->cart.header+0xac,cart->header+0xac,4);
    bool replaced=!carries || gba_legacy_replace(path,id,cart,&old->cart);
    free(old);
    if(!replaced)return true;
    if(!gba_legacy_import(path,id,cart,picked))return false;
    if(!same && (known || info.outcome==SAFE_ABSENT))safe_write(file,&fmt,&record,true);
    return true;
}

static bool select_owner(const char *path,char id[GBA_ID_LEN])
{
    char expected[GBA_ID_LEN];
    active_path[0]=0;
    if(!verified)return false;
    verified=false;
    digest_key(opening.digest,expected);
    if(strcmp(id,expected) || strlen(path)>=sizeof(active_path) ||
       !ensure_owner(id,&opening) || !launch_step(GBA_STEP_OWNER))return false;
    if(!adopt_progress(path,expected,&opening,id))return false;
    if(strcmp(id,expected)) {
        unsigned char owner[GBA_DIGEST_BYTES];
        if(!gba_saveid_owner(id,owner) || memcmp(owner,opening.digest,sizeof(owner)))strcpy(id,expected);
    }
    if(!launch_step(GBA_STEP_DONE))return false;   /* the last card work of the launch: its only 100% */
    strcpy(active_path,path);
    strcpy(active_key,id);
    open_crc=opening.crc;
    if (!__atomic_exchange_n(&preview_busy, 1, __ATOMIC_ACQUIRE)) {
        strcpy(preview_key, id);
        memcpy(preview_digest, opening.digest, sizeof(preview_digest));
        __atomic_store_n(&preview_busy, 0, __ATOMIC_RELEASE);
    }
    return true;
}

bool gba_saveid_migrate(const char *path,char id[GBA_ID_LEN])
{
#ifdef __3DS__
    if(launch_decided) {
        launch_decided=false;
        return active_path[0] && !strcmp(path,active_path) && !strcmp(id,active_key);
    }
#endif
    return select_owner(path,id);
}

bool gba_saveid_open(const char *path,char id[GBA_ID_LEN])
{
#ifdef __3DS__
    /* Per-game options in the library can edit an existing owner. A first
     * launch handles any migration or ROM verification under its progress UI. */
    gba_cart_id cart;
    unsigned char owner[GBA_DIGEST_BYTES];
    bool ok=gba_cart_cached_for_launch(path,&cart) && gba_saveid_preferred(&cart,id) &&
           gba_saveid_owner(id,owner) && !memcmp(owner,cart.digest,sizeof(owner));
    open_crc=ok?cart.crc:0;
    return ok;
#else
    unsigned char h[192];uint32_t crc,size;
    return gba_saveid_resolve(path,h,&crc,&size,id) && gba_saveid_migrate(path,id);
#endif
}

bool gba_state_time_write(const char *path,uint32_t crc,uint32_t saved)
{
    char file[544];uint32_t stamp[2]={crc,saved};
    if(snprintf(file,sizeof(file),"%s.time",path)>=(int)sizeof(file))return false;
    safe_format_t fmt={.size=sizeof(stamp)};
    return safe_write(file,&fmt,stamp,true);
}
uint32_t gba_state_time(const char *path)
{
    /* Version-1 header: magic[8], version, bytes, rom, rom_size, payload CRC.
     * Keep the existing state format readable; metadata is optional. */
    unsigned char header[28];uint32_t crc,stamp[2];char file[544];
    FILE *f=fopen(path,"rb");
    bool ok=f && fread(header,1,sizeof(header),f)==sizeof(header);
    if(f)fclose(f);
    if(!ok || memcmp(header,"BBGBAST1",8))return 0;
    memcpy(&crc,header+24,4);
    if(snprintf(file,sizeof(file),"%s.time",path)>=(int)sizeof(file))return 0;
    f=fopen(file,"rb");ok=f && fread(stamp,1,sizeof(stamp),f)==sizeof(stamp);
    if(f)fclose(f);
    return ok && stamp[0]==crc?stamp[1]:0;
}
