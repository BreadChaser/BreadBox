#include "gba_save_scan.h"
#include "gba_left_behind.h"
#include "question_text.h"
#include "bb_after_game.h"
#include "bb_save.h"
#include "bb_setup.h"
#ifndef BB_RESIDENT_MODULE_BUILD   /* host suites without the save service, Setup or a log have none of these */
bool bb_save_final_failed(void) __attribute__((weak));
unsigned bb_menu_saves_generation(void) __attribute__((weak));
void log_printf(const char *fmt, ...) __attribute__((weak));
unsigned bb_launch_requests(void) __attribute__((weak));
bool bb_setup_saves_busy(void) __attribute__((weak));
#define SETUP_BUSY() (bb_setup_saves_busy && bb_setup_saves_busy())
#define LAUNCH_REQUESTS() (bb_launch_requests ? bb_launch_requests() : 0u)
#define FINAL_FAILED() (bb_save_final_failed && bb_save_final_failed())
#define MENU_GENERATION() (bb_menu_saves_generation ? bb_menu_saves_generation() : 0u)
#define SESSION_LOG(...) do { if (log_printf) log_printf(__VA_ARGS__); } while (0)
#else
#define LAUNCH_REQUESTS() bb_launch_requests()
#define SETUP_BUSY() bb_setup_saves_busy()
#define FINAL_FAILED() bb_save_final_failed()
#define MENU_GENERATION() bb_menu_saves_generation()
#define SESSION_LOG(...) log_printf(__VA_ARGS__)
#endif

_Static_assert(GBA_DIGEST_BYTES == BBP_OWNER_ID_BYTES, "GBA owner identity size");

typedef struct {
    const char *path,*key;
    const gba_cart_id *cart;
} cartridge_legacy;

BB_MENU_CODE static bbp_legacy_result check_legacy(void *context)
{
    const cartridge_legacy *legacy=context;
    return gba_legacy_route_proof(legacy->path,legacy->cart,legacy->key);
}

BB_MENU_CODE static bool foreign_clear(void *context)
{
    const cartridge_legacy *legacy=context;
    return gba_legacy_foreign_proof(legacy->path,legacy->cart,legacy->key)==BBP_LEGACY_CLEAR;
}

typedef struct {
    char key[GBA_ID_LEN],owner_hex[65],tag[14],title[256];
    owner_record record;
    bbp_cartridge_owner check;
    bbp_game old;
    bbm_game move;
    bbp_folder_owner spec;
    cartridge_legacy legacy;
} gba_route_ctx;

BB_MENU_CODE static void build_route_ctx(gba_route_ctx *c,const char *path,const gba_cart_id *cart)
{
    char code[5];
    gba_saveid_key(cart,c->key);
    bbp_owner_hex(cart->digest,c->owner_hex);
    for (unsigned i=0;i<4;i++) {
        unsigned char ch=cart->header[0xac+i];
        code[i]=((ch>='A' && ch<='Z') || (ch>='0' && ch<='9'))?(char)ch:'_';
    }
    code[4]=0;
    snprintf(c->tag,sizeof c->tag,"%s-%.8s",code,c->key+4);
    const char *leaf=strrchr(path,'/');
    leaf=leaf?leaf+1:path;
    const char *dot=strrchr(leaf,'.');
    snprintf(c->title,sizeof c->title,"%.*s",dot?(int)(dot-leaf):(int)strlen(leaf),leaf);
    memcpy(c->record.digest,cart->digest,sizeof c->record.digest);
    c->record.crc=crc32(0,c->record.digest,sizeof c->record.digest);
    c->check=(bbp_cartridge_owner){&c->record,0};
    /* The launch moves this identity's own old files into the folder, but only when no other old family (0.9.4 names,
     * forks, claims) belongs to the game: those stay on the old route until GBA's own import has settled them. */
    c->old=(bbp_game){.system=GBA_SYSTEM_ID,.key=c->key,.history_key=c->key};
    static const char *const gba_records[]={GBA_LEFT_BEHIND,NULL};   /* left in saves/gba on purpose (gba_left_behind.h) */
    static const bbm_left_behind gba_left={.records=gba_records};
    c->move=(bbm_game){.old=&c->old,.dest_history_key=c->owner_hex,.settings_in_config=true,.left_behind=&gba_left};
    c->spec=(bbp_folder_owner){.system_folder=BBP_SYSTEM_FOLDER_GBA,.title=c->title,.tag=c->tag,.owner_record=&c->record,
        .owner_bytes=sizeof c->record,.verify=bbp_verify_cartridge_owner,.context=&c->check,.move=&c->move,
        .move_ok=foreign_clear,.folder_authoritative=true,.keeps_flat=true,
        .legacy_check=check_legacy,.legacy_context=&c->legacy};
    c->legacy=(cartridge_legacy){path,c->key,cart};
}

BB_MENU_CODE static bbp_route_result progress_route_as(const char *path,const gba_cart_id *cart,char *folder,
    size_t cap,bool create,bool batch)
{
    gba_route_ctx c;
    build_route_ctx(&c,path,cart);
    c.spec.batch=batch;
#if defined(__3DS__) || defined(BB_RESIDENT_MODULE_BUILD)
    if(create && !batch)c.spec.launch_publish=bbm_publish_empty_wait;
#endif
    return bbp_route_game_folder(folder,cap,&c.spec,check_legacy,&c.legacy,create);
}
/* Keep the launch identity and request counter together until the session's final writes settle. */
typedef struct { char path[512]; gba_cart_id cart; unsigned launches,generation; } pending_move;
static pending_move *flat_session;   /* handed between the launch route and the after-game worker: only taken or put whole */

static pending_move *take_move(void) { return __atomic_exchange_n(&flat_session,NULL,__ATOMIC_ACQ_REL); }

static void discard_move(void)
{
    free(take_move());
}

/* Stop at safe boundaries. Before commit the flat files still play. After commit recovery completes the folder. */
static bool session_move_stop(void *context)
{
    const pending_move *move=context;
    return LAUNCH_REQUESTS()!=move->launches || MENU_GENERATION()!=move->generation;
}

static void run_move(pending_move *move)
{
    bbp_route_batch_generation(move->generation);
    (void)bbp_route_menu_held(true);
    char folder[512];
    gba_route_ctx c;
    build_route_ctx(&c,move->path,&move->cart);
    bbm_cancel_guard guard;
    bbm_cancel_push(&guard,session_move_stop,move);
    bool ok=gba_finish_adoption_record(move->path,&move->cart);
    bbp_route_result r=BBP_ROUTE_LEGACY;
    if (ok) {
        /* each old folder is listed once for the whole move (the batch's listing cache), not once per candidate file name */
        bbm_batch_cache_begin();
        r=progress_route_as(move->path,&move->cart,folder,sizeof folder,true,true);
        bbm_batch_cache_end();
    }
    bbm_cancel_pop(&guard);
    /* A stopped verification can leave a committed generation. Finish it before publishing the lookup epoch. */
    if (r==BBP_ROUTE_BLOCKED && session_move_stop(move) && bbp_settle_owner(&c.spec,folder,sizeof folder,NULL)==1)
        r=BBP_ROUTE_NEW;
    if (r==BBP_ROUTE_NEW && !session_move_stop(move)) (void)gba_record_rom_owner(move->path,&move->cart);
    SESSION_LOG("move: %s %s after its session\n",c.title,r==BBP_ROUTE_NEW?"moved into its folder":"stays on the released layout");
}

BB_MENU_CODE void gba_saveid_session_move(void)
{
    pending_move *move=take_move();
    if (!move) return;
    move->generation=MENU_GENERATION();
    bool ready=!session_move_stop(move) && !FINAL_FAILED();
    if (ready && SETUP_BUSY()) {   /* still pending: try again after Setup */
        pending_move *none=NULL;
        if (__atomic_compare_exchange_n(&flat_session,&none,move,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
            bb_after_game_post_idle(gba_saveid_session_move);
        else free(move);   /* a newer request took its place and posted itself */
        return;
    }
    if (ready) run_move(move);
    free(move);
}

BB_MENU_CODE bbp_route_result gba_saveid_progress_route(const char *path,const gba_cart_id *cart,char *folder,size_t cap,bool create)
{
    if (create) discard_move();   /* supersede a request still waiting for an idle return */
    bbp_route_result route=progress_route_as(path,cart,folder,cap,create,false);
    if (create && route==BBP_ROUTE_LEGACY && strlen(path)<sizeof ((pending_move *)0)->path) {
        pending_move *move=malloc(sizeof *move);
        if (!move) return route;   /* the game can still play its flat files */
        strcpy(move->path,path);
        move->cart=*cart;
        move->launches=LAUNCH_REQUESTS();
        free(__atomic_exchange_n(&flat_session,move,__ATOMIC_ACQ_REL));
        bb_after_game_post_idle(gba_saveid_session_move);
    }
    return route;
}
BB_MENU_CODE bool gba_saveid_read_rom_owner(const char *owner_file,char path_out[512],gba_cart_id *cart_out)
{
    played_cart rec;
    if (safe_read_exact(owner_file,&rec,sizeof rec)!=SAFE_NAME_PRESENT || !gba_played_record_valid(&rec,sizeof rec))
        return false;
    if (path_out) memcpy(path_out,rec.path,sizeof rec.path);
    if (cart_out) *cart_out=rec.cart;
    return true;
}

BB_MENU_CODE bool gba_saveid_has_legacy(void)
{
    return bbm_system_has_legacy(GBA_SYSTEM_ID,true)!=BBP_LEGACY_CLEAR;
}

BB_MENU_CODE bool gba_saveid_plan_path(const char *path,bb_move_plan *out)
{
    gba_cart_id cart;
    if (out) memset(out,0,sizeof *out);
    if (!path || !out) return false;
    if (!gba_saveid_plan_candidate(path)) return true;
    /* Only a confirmed bank-switched cartridge has nothing to move. Retry read errors next Setup. */
    if (!gba_saveid_resolve_batch(path,&cart)) return gba_cart_too_large(path);
    gba_route_ctx c;
    build_route_ctx(&c,path,&cart);
    return bbm_plan_route(&c.spec,check_legacy,&c.legacy,out);
}
BB_MENU_CODE static bool rev_make_parents(const char *path)
{
    char buf[512];
    if (snprintf(buf,sizeof buf,"%s",path)>=(int)sizeof buf) return false;
    for (char *p=buf;*p;p++) {
        if (*p=='/' && !bbp_root_slash(buf,p)) {
            *p=0;
            if (mkdir(buf,0700)!=0 && errno!=EEXIST) return false;
            *p='/';
        }
    }
    return true;
}

/* Which cartridge a ROM path held, in the new layout: Saves/.rom-owners/gba-<stem>, the only one written once games
 * have folders. The released record (saves/gba/<stem>.rom-owner) is read when this one is absent, never written: a
 * moved game's launch changes nothing in the released layout. */
BB_MENU_CODE bool gba_rom_owner_new_path(const char *path,char file[512])
{
    char legacy[512];
    gba_rom_owner_path(path,legacy);
    const char *leaf=strrchr(legacy,'/');
    return snprintf(file,512,"%s/.rom-owners/gba-%s",BB_PROGRESS_ROOT,leaf?leaf+1:legacy)<512;
}

/* The batch's listing shows no copy of a record at all: not the file, not its backup, not its temp (any of the three
 * may be the only one left after a cut). False: one is listed, or there is no listing. */
BB_MENU_CODE bool gba_saveid_record_absent_cached(const char *file)
{
    char cand[SAFE_PATH_CAP];
    if (bbm_cache_path_lookup(file,NULL,NULL)!=0) return false;
    for (int k=SAFE_BACKUP;k<=SAFE_TEMP;k++)
        if (!safe_candidate_path(cand,file,(safe_source_t)k) || bbm_cache_path_lookup(cand,NULL,NULL)!=0) return false;
    return true;
}

/* The path-owner record of a ROM path, the one reader the proofs and adoption share: the new layout's record first
 * (primary, backup or a completed temp, each validated), then the released one, read only. A record whose only copy
 * is a temp that does not validate was never published (a first write cut short): not written yet, never another
 * revision, and the older evidence behind it still counts. 1 found (path_out, cart_out), 0 none, -1 unknown. */
static int path_owner_read(const char *path,char path_out[512],gba_cart_id *cart_out);
/* A launch reads its ROM path's record three times (the folder proof, the route's adoption check, the record's own
 * refresh), each a dozen card requests when there is none: inside one launch's route scope (gba_saveid_route_scope)
 * the player's thread keeps its last answer while no record was written (any thread) and no transaction renamed
 * anything (the batch fences every change). Each launch starts without one. */
static struct { char path[512]; gba_cart_id cart; int r; uint32_t changes, writes; bool set, on; } owner_memo;
static uint32_t owner_writes;
BB_MENU_CODE void gba_saveid_owner_memo(bool on)
{
    owner_memo.on=on;
    owner_memo.set=false;
}
BB_MENU_CODE int gba_saveid_path_owner(const char *path,char path_out[512],gba_cart_id *cart_out)
{
    bool menu=owner_memo.on && bbm_get_cards()!=NULL;
    uint32_t changes=bbg_changes(),writes=__atomic_load_n(&owner_writes,__ATOMIC_ACQUIRE);
    if (menu && owner_memo.set && owner_memo.changes==changes && owner_memo.writes==writes && !strcmp(owner_memo.path,path)) {
        if (owner_memo.r>0) { strcpy(path_out,owner_memo.path); *cart_out=owner_memo.cart; }
        return owner_memo.r;
    }
    int r=path_owner_read(path,path_out,cart_out);
    /* Cache a positive answer only for an exact path match. The request is then the answer too. */
    if (menu && r!=-1 && strlen(path)<512 && (r<=0 || !strcmp(path,path_out))) {
        snprintf(owner_memo.path,sizeof owner_memo.path,"%s",path);
        if (r>0) owner_memo.cart=*cart_out;
        owner_memo.r=r;
        owner_memo.changes=changes;
        owner_memo.writes=writes;
        owner_memo.set=true;
    }
    return r;
}
static int path_owner_read(const char *path,char path_out[512],gba_cart_id *cart_out)
{
    const safe_format_t fmt={.size=sizeof(played_cart),.deep=gba_played_record_valid};
    char file[512];
    for (int layout=0;layout<2;layout++) {
        if (layout==0 && !gba_rom_owner_new_path(path,file)) return -1;
        if (layout==1) gba_rom_owner_path(path,file);
        /* the batch's listing, or the launch's listing of the old folders: no copy of such a record (read only) */
        if (gba_saveid_record_absent_cached(file) || gba_save_scan_absent(file)) continue;
        safe_info_t info={0};
        played_cart *rec=safe_load(file,&fmt,0,&info);
        if (rec && info.weak) {
            /* the only copy fails its own check (safe_load hands back such a copy when there is no better one):
             * never a record; judged below as a damaged one */
            free(rec);
            rec=NULL;
            info.outcome=SAFE_DAMAGED;
        }
        if (rec) {
            memcpy(path_out,rec->path,512);
            path_out[511]=0;
            *cart_out=rec->cart;
            free(rec);
            return 1;
        }
        if (info.outcome==SAFE_ABSENT) continue;
        unsigned which=0;
        safe_name_t names=safe_candidates(file,&which);
        if (names==SAFE_NAME_UNREADABLE || info.outcome==SAFE_UNREADABLE || info.outcome==SAFE_NO_MEMORY) return -1;
        if (which==(1u<<SAFE_TEMP)) continue;                    /* an incomplete first write: not written yet */
        return -2;                                               /* read, and damaged: a hint lost, never "none" */
    }
    return 0;
}

BB_MENU_CODE bool gba_record_rom_owner(const char *path,const gba_cart_id *cart)
{
    if (!path || !cart || strlen(path)>=512) return false;
    char file[512],had_path[512];
    gba_cart_id had;
    if (!gba_rom_owner_new_path(path,file)) return false;
    int found=gba_saveid_path_owner(path,had_path,&had);   /* the same record already says it: nothing to write */
    if (found==-1) return false;                       /* not readable: nothing is written over what is unknown */
    if (found>0 && !strcasecmp(had_path,path) && !memcmp(had.digest,cart->digest,GBA_DIGEST_BYTES)) return true;
    __atomic_add_fetch(&owner_writes,1,__ATOMIC_ACQ_REL);   /* any remembered answer is stale from here */
    if (!rev_make_parents(file)) return false;
    /* A lone torn first write goes aside as .tmp.bad. */
    if (found==0) (void)gba_first_write_cut(file);
    played_cart rec={0};
    strcpy(rec.path,path);
    rec.cart=*cart;
    rec.crc=crc32(0,(const void *)&rec,offsetof(played_cart,crc));
    const safe_format_t fmt={.size=sizeof rec,.deep=gba_played_record_valid};
    return safe_write(file,&fmt,&rec,true);
}

/* The path record is a hint, never the authority: who owns a ROM path is the ROM's own
 * identity plus the owner records in the game folders. A record that does not name this cartridge at this path
 * (missing, torn, zeroed, another digest: an adoption cut before its record, or another revision's write over a torn
 * one) is rewritten for this cartridge when its own settled folder exists, so the launch routes to that folder and
 * never adopts another game's. Without its own folder nothing changes here (adoption reads the record as before). */
BB_MENU_CODE bool gba_finish_adoption_record(const char *path,const gba_cart_id *cart)
{
    char old_path[512],folder[512];
    gba_cart_id prev;
    bool moved=false;
    int found=gba_saveid_path_owner(path,old_path,&prev);
    if (found==-1) return false;                     /* unreadable: unknown, no launch and no rewrite */
    if (found==1 && !strcasecmp(old_path,path) && !memcmp(prev.digest,cart->digest,GBA_DIGEST_BYTES)) return true;
    if (found==0) return true;                       /* nothing recorded: a first launch publishes as before */
    gba_route_ctx c;
    build_route_ctx(&c,path,cart);
    int own=bbp_settle_owner(&c.spec,folder,sizeof folder,&moved);
    if (own<0) return false;
    return own==0 || gba_record_rom_owner(path,cart);
}

BB_MENU_CODE gba_rev_status gba_adopt_folder_revision(const char *path,const gba_cart_id *cart,
    char *folder_out,size_t cap)
{
    if (!path || !cart || !folder_out || !cap || gba_cart_loose_header(cart->header)) return GBA_REV_NONE;
    char old_path[512];
    gba_cart_id prev_cart;
    int found=gba_saveid_path_owner(path,old_path,&prev_cart);
    if (found==-1) { discard_move(); return GBA_REV_ERROR; }   /* unreadable: unknown */
    if (found!=1) return GBA_REV_NONE;               /* none, or damaged: no previous revision known (a hint only) */
    if (strcasecmp(old_path,path)) return GBA_REV_NONE;
    bool same=!memcmp(prev_cart.digest,cart->digest,GBA_DIGEST_BYTES);
    bool same_code=!memcmp(prev_cart.header+0xac,cart->header+0xac,4);
    if (same || !same_code || gba_cart_loose_header(prev_cart.header)) return GBA_REV_NONE;
    gba_route_ctx next;
    build_route_ctx(&next,path,cart);
    /* An owner or partial import is sufficient to reserve this identity. Never fall through to a second
     * carry from the released path record when resuming an import. */
    bbp_legacy_result own=bbp_legacy_saves(&next.old,1);
    if (own==BBP_LEGACY_CLEAR) own=gba_legacy_family_proof(path,cart,next.key,&prev_cart);
    if (own==BBP_LEGACY_PRESENT) return GBA_REV_NONE;

    discard_move();   /* no flat session on either success or refusal of a revision copy */
    if (own!=BBP_LEGACY_CLEAR) return GBA_REV_ERROR;
    gba_route_ctx prev;
    build_route_ctx(&prev,path,&prev_cart);
    char folder[512];
    int settled=bbp_settle_owner(&prev.spec,folder,sizeof folder,NULL);
    if (settled<0) return GBA_REV_ERROR;
    bbm_seed seed={.target=&next.spec,.source=prev.old,.previous=&prev.spec};
    if (settled) seed.source.progress_dir=folder;
    else {
        unsigned char digest[GBA_DIGEST_BYTES];
        if (!gba_legacy_preferred(prev.key,prev.key) || !gba_saveid_owner(prev.key,digest) ||
            memcmp(digest,prev_cart.digest,sizeof digest)) return GBA_REV_ERROR;
    }
    next.spec.fill=bbm_seed_game;
    next.spec.fill_context=&seed;
    if (!bbp_publish_game_folder(folder_out,cap,&next.spec)) return GBA_REV_ERROR;
    (void)gba_record_rom_owner(path,cart);
    return GBA_REV_ADOPTED;
}

/* Earlier saves from the game's options before play (bbp_earlier_saves). */
/* Weak here only: the standalone GBA host tests link no folder module. Every other caller keeps the strong
   declaration, so a build that loses the definition fails at link time and not at boot. */
extern bool bbp_launch_armed(void) __attribute__((weak));
BB_MENU_CODE int gba_saveid_earlier_saves(const char *path)
{
    gba_cart_id cart;
    gba_route_ctx c;
    if (!path) return -1;
    bool launch=bbp_launch_armed && bbp_launch_armed();
    if (!launch || !gba_cart_cached_for_launch(path,&cart)) {
        int checked=gba_cart_menu_check(path,&cart,launch);
        if (checked<=0) return checked<0?BBP_EARLIER_CANCELLED:-1;
    }
    build_route_ctx(&c,path,&cart);
    return bbp_earlier_saves(&c.spec);
}

BB_MENU_CODE int gba_saveid_move_path(const char *path)
{
    gba_cart_id cart;
    char folder[512];
    if (!path || !gba_saveid_resolve_verified(path,&cart) || !gba_finish_adoption_record(path,&cart)) return 3;
    switch (progress_route_as(path,&cart,folder,sizeof folder,true,true)) {   /* a batch move, never a launch */
    case BBP_ROUTE_NEW: (void)gba_record_rom_owner(path,&cart); return 0;
    case BBP_ROUTE_LEGACY: return 2;
    default: return 3;
    }
}
