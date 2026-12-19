/* Check the old cartridge families before claiming a new progress folder. */
#pragma GCC optimize("Oz")
#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#define __3DS__ 1   /* as bb_move.c: sd_stamp asks the card for a file's time in the module too */
#endif
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "gba_cart.h"
#include "gba_saveid.h"
#include "gba_save_scan.h"
#include "bb_move.h"
#include "cold_code.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>

#ifdef __3DS__
#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT_TEXT_CONST;
#endif
#endif

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif
/* after the shim: the receipt header's inline checksum calls the module's crc32 */
#include "gba_legacy_receipt.h"
#include "sd_stamp.h"
#define CANCELLED() bbm_cancelled()   /* the move's stop request (Setup's or the session move's), and the close/HOME checkpoint */

/* The old name families of a game count as settled (not a reason to leave it on the released layout) when its complete
 * import receipt (gb3-<key>.imported, written only after every copy was verified) is valid, names this key as the one
 * that plays, and every old file found beside it is one the receipt lists with the size and SD time it had, or a
 * record that names this cartridge. Anything else (a fork, an unlisted file, a changed file, another cartridge's
 * claim) is the old answer: present. */
typedef struct {
    bbp_legacy_names names;
    bool found;
    const legacy_receipt *receipt;     /* non-NULL: settled mode (the foreign proof only) */
    const gba_legacy_names *families;
    const char *const *forks;
    const gba_cart_id *cart,*previous;
    const char *path;
    unsigned folder, seen;             /* the folder being listed; the families whose payload was found */
} folder_proof;

static const char *const old_folders[GBA_SAVE_FOLDERS]={BBP_OLD_SAVES(GBA_SYSTEM_ID),BBP_OLD_STATES(GBA_SYSTEM_ID),
    BBP_CONFIG_DIR,BBP_OLD_GAMES(GBA_SYSTEM_ID),BBP_OLD_CHEATS(GBA_SYSTEM_ID)};

/* Each entry is used by its string, folder and family: a checksummed but malformed receipt is not a receipt. */
static bool entries_valid(const legacy_receipt *r)
{
    for (uint32_t i=0;i<r->count;i++) {
        const legacy_file *f=&r->files[i];
        if (!memchr(f->source,0,sizeof f->source) || f->folder>=GBA_SAVE_FOLDERS || f->family>=GBA_LEGACY_NEW ||
            !(r->selected&(1u<<f->family)) || f->suffix>strlen(f->source)) return false;
    }
    return true;
}

/* The old file's bytes against the CRC the import recorded: the size and SD time can be put back by a card copy. */
static bool content_matches(const char *file,const legacy_file *f)
{
    FILE *in=fopen(file,"rb");
    if (!in) return false;
    unsigned char small[4096],*buf=malloc(65536);   /* 64 KiB reads: few card requests; 4 KiB when the heap has no room */
    size_t cap=buf?65536:sizeof small;
    if (!buf) buf=small;
    uint32_t crc=0;
    uint64_t left=f->bytes;
    bool ok=true;
    while (left && ok) {
        size_t n=left<cap?(size_t)left:cap;
        ok=!CANCELLED() && fread(buf,1,n,in)==n;
        if (ok) crc=crc32(crc,buf,(uInt)n);
        left-=n;
    }
    if (buf!=small) free(buf);
    ok=ok && fgetc(in)==EOF && !ferror(in);
    return fclose(in)==0 && ok && crc==f->crc;
}

/* The receipt of the key that plays, or NULL (absent, damaged, another key's choice, unreadable: not settled). */
static legacy_receipt *settled_receipt(const char *id)
{
    char file[512];
    if (bbp_path(file,sizeof file,BBP_IDENTITY,BBP_GAME(GBA_SYSTEM_ID,id),0,".imported")>=(int)sizeof file) return NULL;
    FILE *f=fopen(file,"rb");
    if (!f) return NULL;
    legacy_receipt head,*r=NULL;
    bool ok=fread(&head,1,sizeof head,f)==sizeof head && !memcmp(head.magic,"BBGBAIM4",8) && head.count<=LEGACY_MAX_FILES;
    size_t tail=ok?head.count*sizeof(legacy_file):0,size=sizeof head+tail;
    if (ok && (r=malloc(size))) {
        memcpy(r,&head,sizeof head);
        ok=(!tail || fread(r->files,1,tail,f)==tail) && fgetc(f)==EOF && !ferror(f);
    } else ok=false;
    ok=fclose(f)==0 && ok && r && receipt_valid(r,size) && !strcmp(r->preferred,id) && entries_valid(r);
    if (!ok) { free(r); return NULL; }
    return r;
}

static bool ends_ci(const char *s,const char *suf)
{
    size_t sl=strlen(s),fl=strlen(suf);
    return sl>=fl && !strcasecmp(s+sl-fl,suf);
}

static bool basename_record(const char *name)
{
    return ends_ci(name,".id") || ends_ci(name,".id.bak") || ends_ci(name,".id.tmp") || ends_ci(name,".id.bad");
}

/* <game>.id (and its .bak/.tmp/.bad): 0.9.4's claim, "gba-CODE-crc" or "gbs-CODE-sample" (one newline allowed). It
 * must name this cartridge's own full or sample family. */
static bool basename_record_ours(const gba_legacy_names *families,const char *name)
{
    char file[512],text[20];
    if (snprintf(file,sizeof file,"%s/%s",old_folders[BATTERIES],name)>=(int)sizeof file) return false;
    FILE *f=fopen(file,"rb");
    if (!f) return false;
    size_t n=fread(text,1,sizeof text-1,f);
    bool ok=!ferror(f) && feof(f);
    ok=fclose(f)==0 && ok && (n==17 || (n==18 && text[17]=='\n'));
    if (!ok) return false;
    text[17]=0;
    return !strcmp(text,(*families)[GBA_LEGACY_FULL]) || !strcmp(text,(*families)[GBA_LEGACY_SAMPLE]);
}

/* The claim record of old family `source`: valid, for that family, and this cartridge's digest. */
static bool claim_ours(const char *source,const gba_cart_id *cart)
{
    char normalized[256],file[512];
    legacy_claim claim;
    gba_legacy_claim_source(normalized,source);
    gba_legacy_claim_path(file,normalized);
    return safe_read_exact(file,&claim,sizeof claim)==SAFE_NAME_PRESENT && memchr(claim.source,0,sizeof claim.source) &&
        claim.crc==crc32(0,(const void *)&claim,offsetof(legacy_claim,crc)) && !strcmp(claim.source,normalized) &&
        !memcmp(claim.digest,cart->digest,GBA_DIGEST_BYTES);
}

/* A "<8 hex>.legacy-claim" record (or its .bak/.tmp) in saves/gba: whichever family it is for, it must be this
 * cartridge's; the families the payload files belong to are checked by claim_ours below. */
static bool claim_record_ours(const gba_cart_id *cart,const char *name)
{
    char file[512];
    if (snprintf(file,sizeof file,"%s/%s",old_folders[BATTERIES],name)>=(int)sizeof file) return false;
    legacy_claim claim;
    if (safe_read_exact(file,&claim,sizeof claim)!=SAFE_NAME_PRESENT || !memchr(claim.source,0,sizeof claim.source) ||
        claim.crc!=crc32(0,(const void *)&claim,offsetof(legacy_claim,crc))) return false;
    return !memcmp(claim.digest,cart->digest,GBA_DIGEST_BYTES);
}

/* One old entry that matched a family name: tolerated only when the receipt (or a record of ours) accounts for it. */
static bool settled_entry(folder_proof *p,const char *name)
{
    for (const char *const *f=p->forks;*f;++f) if (!strncasecmp(name,*f,strlen(*f))) return false;
    if (p->folder==BATTERIES) {
        if (basename_record(name))
            return basename_record_ours(p->families,name);
        if (strstr(name,".legacy-claim")) return claim_record_ours(p->cart,name);
    }
    const legacy_receipt *r=p->receipt;
    for (uint32_t i=0;i<r->count;i++) {
        const legacy_file *f=&r->files[i];
        if (f->folder!=p->folder || strcasecmp(f->source,name)) continue;
        char file[512];
        struct stat st={0};
        if (!f->known || !f->stamp ||
            snprintf(file,sizeof file,"%s/%s",old_folders[p->folder],name)>=(int)sizeof file ||
            stat(file,&st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size!=f->bytes ||
            sd_stamp(file,&st)!=f->stamp || !content_matches(file,f)) return false;
        p->seen|=1u<<f->family;
        return true;
    }
    return false;
}

static bool old_progress(const char *name,uint64_t bytes,void *data)
{
    folder_proof *proof=data;
    (void)bytes;
    if (!bbp_legacy_name_matches(name,&proof->names)) return true;
    if (proof->previous) {
        /* The basename and sampled key can be shared. Evidence explicitly belonging to the previous
         * cartridge does not reserve the replacement. Unclaimed files still go through normal import. */
        if (proof->folder==BATTERIES) {
            if (strstr(name,".legacy-claim") && claim_record_ours(proof->previous,name)) return true;
            if (basename_record(name)) {
                gba_legacy_names old={0};
                if (!gba_legacy_find_names(proof->path,proof->previous,old)) { proof->found=true; return false; }
                if (basename_record_ours(&old,name)) return true;
            }
        }
        for (unsigned i=0;i<GBA_LEGACY_NEW;i++) {
            const char *key=(*proof->families)[i];
            size_t n=strlen(key);
            if (n && !strncasecmp(key,name,n) && name[n]=='.' && claim_ours(key,proof->previous)) return true;
        }
    }
    if (proof->receipt && settled_entry(proof,name)) return true;
    proof->found=true;
    return false;
}

/* own: this identity's own old files count as progress (the route proof); without it only other families do
 * (the 0.9.4 names, forks, claims): the move may take the identity's files into the folder only then. */
static bbp_legacy_result family_proof(const char *path,const gba_cart_id *cart,const char *id,bool own,const gba_cart_id *previous)
{
    gba_legacy_names names_to_check={0};
    if (!gba_legacy_find_names(path,cart,names_to_check)) return BBP_LEGACY_PRESENT;
    const char *stem=names_to_check[GBA_LEGACY_NAME];
    /* A control character, or an 8.3 short name ("RUBY~1": what FAT shows for a long name, not the name 0.9.4 used),
     * cannot be matched to what 0.9.4 named. A long name with a "~" ("Ruby ~ Copy") is literal, and an accented name
     * too: compared byte for byte (only an old save under a differently cased accented spelling is not seen, and it
     * stays where it is, untouched). */
    size_t stem_len=strlen(stem);
    const char *tilde=strrchr(stem,'~');
    if (tilde && stem_len<=8 && tilde>stem && tilde[1] && strspn(tilde+1,"0123456789")==strlen(tilde+1) &&
        !strchr(stem,' '))
        return BBP_LEGACY_PRESENT;
    for (const unsigned char *p=(const unsigned char *)stem;*p;++p)
        if (*p<0x20 || *p==0x7f) return BBP_LEGACY_PRESENT;
    bbp_game names[GBA_LEGACY_NEW+1]={{.system=GBA_SYSTEM_ID,.key=id,.history_key=id}};
    char file[512],record_names[GBA_LEGACY_NEW+1][48];
    gba_rom_owner_path(path,file);
    snprintf(record_names[0],sizeof record_names[0],"%s",strrchr(file,'/')+1);
    /* Even an orphaned gb4 fork retains the first 30 bits of the current
     * key. A gb2 record used an older digest, so its prefix cannot prove
     * that it belongs to a different cartridge. */
    char fork_prefix[11];
    snprintf(fork_prefix,sizeof fork_prefix,"gb4-%.6s",id+4);
    const char *const fork_prefixes[]={"gb2-",fork_prefix,NULL};
    const char *records[GBA_LEGACY_NEW+2]={record_names[0]};
    legacy_receipt *settled=own?NULL:settled_receipt(id);   /* settled mode: the foreign proof of a game 0.9.5 imported */
    folder_proof proof={.names={.games=names+(own?0:1),.count=own?1:0,.profile=true,
        .record_names=own?records:records+1,.unresolved_prefixes=fork_prefixes},
        .receipt=settled,.families=&names_to_check,.forks=fork_prefixes,.cart=cart,.previous=previous,.path=path};
    for (unsigned i=0;i<GBA_LEGACY_NEW;i++) if (names_to_check[i][0]) {
        size_t next=proof.names.count+++(own?0:1);
        names[next]=(bbp_game){.system=GBA_SYSTEM_ID,.key=names_to_check[i],.history_key=names_to_check[i]};
        char normalized[sizeof names_to_check[0]];
        gba_legacy_claim_source(normalized,names_to_check[i]);
        gba_legacy_claim_path(file,normalized);
        char *record=record_names[next];
        snprintf(record,sizeof record_names[0],"%s",strrchr(file,'/')+1);
        records[next]=record;
    }
    bool listed=true;
    for (unsigned i=0;i<GBA_SAVE_FOLDERS && listed && !proof.found;i++) {
        if (previous && (i==SETTINGS || i==PROFILES)) continue;
        if (i!=BATTERIES) proof.names.record_names=NULL;
        proof.folder=i;
        listed=gba_save_scan_visit(i,"",old_progress,&proof);
    }
    const bool have_receipt=settled!=NULL;
    /* the old names the import recorded must be the ones today's path gives: a ROM renamed since leaves old files
     * under names nobody lists now (evidence present, not settled) */
    bool names_ok=true;
    for (unsigned i=0;settled && i<GBA_LEGACY_NEW;i++)
        if (strcmp(settled->names[i],names_to_check[i])) names_ok=false;
    bool settled_ok=have_receipt && names_ok && listed && !proof.found;
    /* every old family whose payload was found must be claimed by this cartridge */
    for (unsigned i=0;settled_ok && i<GBA_LEGACY_NEW;i++)
        if ((proof.seen&(1u<<i)) && !claim_ours(names_to_check[i],cart)) settled_ok=false;
    free(settled);
    if (!listed) return proof.found?BBP_LEGACY_PRESENT:BBP_LEGACY_UNREADABLE;
    if (proof.found || (have_receipt && !settled_ok)) return BBP_LEGACY_PRESENT;
    /* The importer never reads the old families' backup rings. They cannot supply a replacement's
     * own save. Its digest key was checked separately, and unresolved forks still count. */
    return bbp_legacy_backups(proof.names.games,(previous || have_receipt)?0:proof.names.count,fork_prefixes);
}

static bool inv_owner_matches_clean(const char *file,const char *path,const gba_cart_id *cart);

/* What the path-owner record says about this ROM path (gba_saveid_path_owner, the one reader): 0 nothing or not yet
 * written or not usable (damaged, another path: a hint lost), 1 this cartridge, 2 another (a revision replaced at the
 * same path), -1 unknown (not readable: never "none"). A batch skips the read
 * when its listing shows no new record and its inventory proves the released one absent or this cartridge's. */
static int path_record(const char *path,const gba_cart_id *cart)
{
    char fresh[512],legacy[512],prev_path[512];
    gba_cart_id prev;
    if (!gba_rom_owner_new_path(path,fresh)) return -1;
    gba_rom_owner_path(path,legacy);
    bool released_absent=gba_save_scan_absent(legacy);
    if (gba_saveid_record_absent_cached(fresh) && (released_absent || inv_owner_matches_clean(legacy,path,cart)))
        return released_absent?0:1;
    int r=gba_saveid_path_owner(path,prev_path,&prev);
    if (r==-1) return -1;                          /* unreadable: unknown */
    if (r!=1 || strcasecmp(prev_path,path)) return 0;   /* none, damaged or of another path: no previous revision known */
    return !memcmp(prev.digest,cart->digest,GBA_DIGEST_BYTES)?1:2;
}

bbp_legacy_result gba_legacy_route_proof(const char *path,const gba_cart_id *cart,const char *id)
{
    int rec=path_record(path,cart);                 /* another revision played here: its progress is adopted first */
    if (rec<0) return BBP_LEGACY_UNREADABLE;
    if (rec==2) return BBP_LEGACY_PRESENT;
    return family_proof(path,cart,id,true,NULL);
}

/* Old files that belong to this cartridge alone (its 0.9.4 names and claims, forks), whatever the path record says. */
bbp_legacy_result gba_legacy_family_proof(const char *path,const gba_cart_id *cart,const char *id,const gba_cart_id *previous)
{
    return family_proof(path,cart,id,false,previous);
}

static bool inv_id_owner_matches_clean(const char *file,const char *path,const gba_cart_id *cart);

bbp_legacy_result gba_legacy_foreign_proof(const char *path,const gba_cart_id *cart,const char *id)
{
    /* The batch cannot decide a replacement. Only its verified launch may select the previous owner. */
    char file[512];
    unsigned which=0;
    int rec=path_record(path,cart);
    if (rec<0) return BBP_LEGACY_UNREADABLE;
    if (rec==2) return BBP_LEGACY_PRESENT;
    /* If a legacy saves/gba/<id>.owner exists for another cartridge digest (or is unreadable), never adopt its files. */
    bbp_path(file,sizeof file,BBP_IDENTITY,BBP_GAME(GBA_SYSTEM_ID,id),0,".owner");
    if (!gba_save_scan_absent(file) && !inv_id_owner_matches_clean(file,path,cart)) {
        which=0;
        safe_name_t id_owner=safe_candidates(file,&which);
        if (id_owner==SAFE_NAME_UNREADABLE) return BBP_LEGACY_UNREADABLE;
        if (id_owner==SAFE_NAME_PRESENT) {
            unsigned char digest[GBA_DIGEST_BYTES];
            if (!gba_saveid_owner(id,digest) || memcmp(digest,cart->digest,GBA_DIGEST_BYTES))
                return BBP_LEGACY_PRESENT;
        }
    }
    return family_proof(path,cart,id,false,NULL);
}

/* ---- batch-scoped GBA legacy inventory for fast first-boot planning (zero full hashes on non-candidates) ---- */
typedef struct {
    char key[GBA_ID_LEN];
    bool matched;
} gba_inv_key;

typedef struct {
    char path[512];
    char key[GBA_ID_LEN];
    gba_cart_id cart;
} gba_inv_owner;

typedef struct {
    char path[512];
    gba_cart_id cart;
    bool id_owner_ok;
    bool full_verified;
} gba_resolved_entry;

typedef struct {
    bool has_any, unreadable, has_hints;
    gba_inv_key *keys;
    unsigned nkeys, cap_keys;
    gba_inv_owner *owners;
    unsigned nowners, cap_owners;
    gba_resolved_entry *resolved;
    unsigned nresolved, cap_resolved;
    char (*codes)[5];
    unsigned ncodes, cap_codes;
    char (*stems)[128];
    unsigned nstems, cap_stems;
    unsigned orphan_keys;
} gba_plan_inv;

static gba_plan_inv *plan_inv BB_LATE_BSS;
static bool gba_scope_open BB_LATE_BSS;
static struct {
    unsigned sample_hits, cache_hits, full_fallbacks, tie_fallbacks;
} gba_plan_counters BB_LATE_BSS;

static bool inv_owner_matches_clean(const char *file,const char *path,const gba_cart_id *cart)
{
    gba_plan_inv *inv=plan_inv;
    if (!inv || !bbm_batch_cache_active()) return false;
    char bak[SAFE_PATH_CAP], tmp[SAFE_PATH_CAP];
    if (!safe_candidate_path(bak,file,SAFE_BACKUP) || !safe_candidate_path(tmp,file,SAFE_TEMP)) return false;
    if (bbm_cache_path_lookup(bak,NULL,NULL)!=0 || bbm_cache_path_lookup(tmp,NULL,NULL)!=0) return false;
    for (unsigned i=0;i<inv->nowners;i++) {
        if (!strcasecmp(inv->owners[i].path,path) && !memcmp(inv->owners[i].cart.digest,cart->digest,GBA_DIGEST_BYTES))
            return true;
    }
    return false;
}

static bool inv_id_owner_matches_clean(const char *file,const char *path,const gba_cart_id *cart)
{
    gba_plan_inv *inv=plan_inv;
    if (!inv || !bbm_batch_cache_active()) return false;
    char bak[SAFE_PATH_CAP], tmp[SAFE_PATH_CAP];
    if (!safe_candidate_path(bak,file,SAFE_BACKUP) || !safe_candidate_path(tmp,file,SAFE_TEMP)) return false;
    if (bbm_cache_path_lookup(bak,NULL,NULL)!=0 || bbm_cache_path_lookup(tmp,NULL,NULL)!=0) return false;
    if (bbm_cache_path_lookup(file,NULL,NULL)!=1) return false;
    for (unsigned i=0;i<inv->nresolved;i++) {
        if (!strcasecmp(inv->resolved[i].path,path) && inv->resolved[i].id_owner_ok &&
            !memcmp(inv->resolved[i].cart.digest,cart->digest,GBA_DIGEST_BYTES))
            return true;
    }
    struct { unsigned char digest[GBA_DIGEST_BYTES]; uint32_t crc; } rec;
    if (safe_read_exact(file,&rec,sizeof rec)!=SAFE_NAME_PRESENT) return false;
    if (rec.crc!=crc32(0,rec.digest,sizeof rec.digest)) return false;
    if (memcmp(rec.digest,cart->digest,GBA_DIGEST_BYTES)!=0) return false;
    for (unsigned i=0;i<inv->nresolved;i++) {
        if (!strcasecmp(inv->resolved[i].path,path)) {
            inv->resolved[i].id_owner_ok=true;
            break;
        }
    }
    return true;
}

static bool inv_grow(void **ptr,unsigned *cap,size_t elem)
{
    unsigned next=*cap?*cap*2:16;
    void *p=realloc(*ptr,(size_t)next*elem);
    if (!p) return false;
    *ptr=p;*cap=next;
    return true;
}

static void inv_add_key(gba_plan_inv *inv,const char *key)
{
    for (unsigned i=0;i<inv->nkeys;i++)
        if (!strcasecmp(inv->keys[i].key,key)) return;
    if (inv->nkeys==inv->cap_keys && !inv_grow((void **)&inv->keys,&inv->cap_keys,sizeof *inv->keys)) {
        inv->unreadable=true;return;
    }
    snprintf(inv->keys[inv->nkeys].key,sizeof inv->keys[0].key,"%s",key);
    inv->keys[inv->nkeys++].matched=false;
}

static void inv_add_code(gba_plan_inv *inv,const char code[4])
{
    char norm[5];
    for (unsigned i=0;i<4;i++) {
        unsigned char c=(unsigned char)code[i];
        if (c>='a' && c<='z') c=(unsigned char)(c-'a'+'A');
        norm[i]=(char)c;
    }
    norm[4]=0;
    for (unsigned i=0;i<inv->ncodes;i++)
        if (!strcmp(inv->codes[i],norm)) return;
    if (inv->ncodes==inv->cap_codes && !inv_grow((void **)&inv->codes,&inv->cap_codes,sizeof *inv->codes)) {
        inv->unreadable=true;return;
    }
    memcpy(inv->codes[inv->ncodes++],norm,5);
}

static void inv_add_stem(gba_plan_inv *inv,const char *name)
{
    char buf[128];
    if (!bbm_strip_recovery_suffix(name,buf,sizeof buf)) snprintf(buf,sizeof buf,"%s",name);
    for (int pass=0;pass<3;pass++) {
        static const char *const ext[]={".rep",".tmp",".bak",".thm",".time",".sav",".rtc",".state",".cht",".ini","-controls"};
        bool stripped=false;
        for (unsigned i=0;i<sizeof ext/sizeof ext[0];i++) {
            if (ends_ci(buf,ext[i])) { buf[strlen(buf)-strlen(ext[i])]=0; stripped=true; break; }
        }
        size_t len=strlen(buf);
        if (!stripped && len>=4 && buf[len-4]=='.' && (buf[len-3]=='s' || buf[len-3]=='S') &&
            (buf[len-2]=='t' || buf[len-2]=='T') && buf[len-1]>='0' && buf[len-1]<='9') {
            buf[len-4]=0; stripped=true;
        }
        if (!stripped && len>=5 && buf[len-5]=='.' && (buf[len-4]=='s' || buf[len-4]=='S') &&
            (buf[len-3]=='t' || buf[len-3]=='T') && buf[len-2]>='0' && buf[len-2]<='9' &&
            buf[len-1]>='0' && buf[len-1]<='9') {
            buf[len-5]=0; stripped=true;
        }
        if (!stripped) break;
    }
    if (!buf[0]) return;
    for (unsigned i=0;i<inv->nstems;i++)
        if (!strcasecmp(inv->stems[i],buf)) return;
    if (inv->nstems==inv->cap_stems && !inv_grow((void **)&inv->stems,&inv->cap_stems,sizeof *inv->stems)) {
        inv->unreadable=true;return;
    }
    snprintf(inv->stems[inv->nstems++],sizeof inv->stems[0],"%s",buf);
}

static void inv_add_owner(gba_plan_inv *inv,const char *owner_file)
{
    char rom_path[512],key[GBA_ID_LEN];
    gba_cart_id cart;
    if (!gba_saveid_read_rom_owner(owner_file,rom_path,&cart)) return;
    bool is_zip=ends_ci(rom_path,".zip");
    bool is_dir=false;
    uint64_t sz=UINT64_MAX;
    int cached=bbm_cache_path_lookup(rom_path,&is_dir,&sz);
    if (cached==0 || (cached==1 && is_dir)) return;
    if (cached==1 && !is_zip && sz!=UINT64_MAX) {
        if (sz!=cart.size) return;
    } else if (cached<0 || (!is_zip && sz==UINT64_MAX)) {
        struct stat st;
        if (stat(rom_path,&st) || !S_ISREG(st.st_mode)) return;
        if (!is_zip && (uint64_t)st.st_size!=cart.size) return;
    }
    gba_saveid_key(&cart,key);
    if (inv->nowners==inv->cap_owners && !inv_grow((void **)&inv->owners,&inv->cap_owners,sizeof *inv->owners)) {
        inv->unreadable=true;return;
    }
    snprintf(inv->owners[inv->nowners].path,sizeof inv->owners[0].path,"%s",rom_path);
    snprintf(inv->owners[inv->nowners].key,sizeof inv->owners[0].key,"%s",key);
    inv->owners[inv->nowners].cart=cart;
    inv->nowners++;
}

static void inv_add_resolved(gba_plan_inv *inv,const char *path,const gba_cart_id *cart,bool full_verified)
{
    if (!inv || !path || !cart) return;
    for (unsigned i=0;i<inv->nresolved;i++) {
        if (!strcasecmp(inv->resolved[i].path,path)) {
            if (memcmp(inv->resolved[i].cart.digest,cart->digest,GBA_DIGEST_BYTES)!=0)
                inv->resolved[i].id_owner_ok=inv->resolved[i].full_verified=false;
            inv->resolved[i].cart=*cart;
            inv->resolved[i].full_verified=inv->resolved[i].full_verified || full_verified;
            return;
        }
    }
    if (inv->nresolved==inv->cap_resolved && !inv_grow((void **)&inv->resolved,&inv->cap_resolved,sizeof *inv->resolved))
        return;
    snprintf(inv->resolved[inv->nresolved].path,sizeof inv->resolved[0].path,"%s",path);
    inv->resolved[inv->nresolved].id_owner_ok=false;
    inv->resolved[inv->nresolved].full_verified=full_verified;
    inv->resolved[inv->nresolved++].cart=*cart;
}

typedef struct {
    gba_plan_inv *inv;
    const char *dir_path;
    bool is_saves, is_config, is_backups;
} inv_visit_ctx;

static bool inv_handle_entry(const char *name,bool is_dir,uint64_t size,void *arg)
{
    (void)is_dir;
    (void)size;
    inv_visit_ctx *v=arg;
    gba_plan_inv *inv=v->inv;
    if (!strcmp(name,".") || !strcmp(name,"..")) return true;
    char base[128];
    if (v->is_config) {
        if (name[0]=='.' || !bbm_strip_recovery_suffix(name,base,sizeof base) || !ends_ci(base,".ini") ||
            ends_ci(base,"-settings.ini") || ends_ci(base,"-controls.ini") || !strchr(base,'-'))
            return true;
        name=base;
    }
    if (v->is_backups) {
        if (name[0]=='.') return true;
        if (!strncasecmp(name,"gba-",4)) name+=4;
        if (!strncasecmp(name,"gb3-",4) && strlen(name)>=GBA_ID_LEN-1 &&
            (name[GBA_ID_LEN-1]=='.' || name[GBA_ID_LEN-1]=='-' || !name[GBA_ID_LEN-1])) {
            char key[GBA_ID_LEN];
            memcpy(key,name,GBA_ID_LEN-1);
            key[GBA_ID_LEN-1]=0;
            inv->has_any=true;
            inv_add_key(inv,key);
        } else if ((!strncasecmp(name,"gba-",4) || !strncasecmp(name,"gbs-",4)) && strlen(name)>=8) {
            inv->has_any=true;
            inv_add_code(inv,name+4);
        } else if (!strncasecmp(name,"gb4-",4) || !strncasecmp(name,"gb2-",4)) {
            inv->has_any=true;
        }
        return true;
    }
    if (v->is_saves && ends_ci(name,".rom-owner")) {
        char full[512];
        if (snprintf(full,sizeof full,"%s/%s",v->dir_path,name)<(int)sizeof full)
            inv_add_owner(inv,full);
        return true;
    }
    if (v->is_saves && ends_ci(name,".claim")) return true;
    inv->has_any=true;
    if (!strncasecmp(name,"gb3-",4) && strlen(name)>=GBA_ID_LEN-1 &&
        (name[GBA_ID_LEN-1]=='.' || name[GBA_ID_LEN-1]=='-' || !name[GBA_ID_LEN-1])) {
        char key[GBA_ID_LEN];
        memcpy(key,name,GBA_ID_LEN-1);
        key[GBA_ID_LEN-1]=0;
        inv_add_key(inv,key);
    } else if ((!strncasecmp(name,"gba-",4) || !strncasecmp(name,"gbs-",4)) && strlen(name)>=8) {
        inv_add_code(inv,name+4);
    } else if (!strncasecmp(name,"gb4-",4) || !strncasecmp(name,"gb2-",4)) {
        return true;
    } else {
        inv_add_stem(inv,name);
    }
    return true;
}

static void inv_scan_dir(gba_plan_inv *inv,const char *dir_path,bool is_saves,bool is_config,bool is_backups)
{
    inv_visit_ctx v={inv,dir_path,is_saves,is_config,is_backups};
    if (bbm_batch_cache_active()) {
        if (!bbm_cache_visit(dir_path,inv_handle_entry,&v)) inv->unreadable=true;
        return;
    }
    DIR *dir=opendir(dir_path);
    if (!dir) { if (errno!=ENOENT) inv->unreadable=true; return; }
    for (;;) {
        errno=0;
        struct dirent *e=readdir(dir);
        if (!e) { if (errno) inv->unreadable=true; break; }
        inv_handle_entry(e->d_name,false,0,&v);
    }
    closedir(dir);
}

static void inv_free(gba_plan_inv *inv)
{
    if (!inv) return;
    free(inv->keys);
    free(inv->owners);
    free(inv->resolved);
    free(inv->codes);
    free(inv->stems);
    free(inv);
}

static void gba_batch_cleanup(void)
{
    inv_free(plan_inv);
    plan_inv=NULL;
    gba_save_scan_end();
}

void gba_saveid_plan_scope(bool open)
{
    if (!open) {
        if (gba_scope_open) {
            gba_scope_open=false;
            bbm_batch_cache_end();
        } else if (plan_inv) {
            gba_batch_cleanup();
        }
        return;
    }
    if (!gba_scope_open) {
        bbm_batch_cache_begin();
        gba_scope_open=true;
    }
    if (plan_inv) return;
    memset(&gba_plan_counters,0,sizeof gba_plan_counters);
    bbm_batch_register_cleanup(gba_batch_cleanup);
    gba_save_scan_begin();
    gba_plan_inv *inv=calloc(1,sizeof *inv);
    if (!inv) return;
    static const bbp_kind kinds[]={BBP_FOLDER_SAVES,BBP_FOLDER_STATES,BBP_FOLDER_GAMES,BBP_FOLDER_CHEATS};
    bbp_game g={.system=GBA_SYSTEM_ID};
    for (unsigned i=0;i<sizeof kinds/sizeof kinds[0];i++) {
        char dir[512];
        if (bbp_path(dir,sizeof dir,kinds[i],&g,0,NULL)<(int)sizeof dir)
            inv_scan_dir(inv,dir,kinds[i]==BBP_FOLDER_SAVES,false,false);
    }
    inv_scan_dir(inv,BBP_CONFIG_DIR,false,true,false);
    inv_scan_dir(inv,BBP_BACKUPS_DIR,false,false,true);
    char hdir[256];
    if (bbp_path(hdir,sizeof hdir,BBP_ID_CACHE_DIR,&g,0,NULL)<(int)sizeof hdir)
        inv->has_hints=(bbm_cache_dir_exists(hdir)!=0);
    for (unsigned i=0;i<inv->nowners;i++) {
        for (unsigned j=0;j<inv->nkeys;j++) {
            if (!strcasecmp(inv->keys[j].key,inv->owners[i].key)) {
                inv->keys[j].matched=true;
                break;
            }
        }
    }
    for (unsigned j=0;j<inv->nkeys;j++)
        if (!inv->keys[j].matched) inv->orphan_keys++;
    plan_inv=inv;
}

void gba_saveid_plan_stats(unsigned *sample_hits,unsigned *cache_hits,unsigned *full_fallbacks,unsigned *tie_fallbacks)
{
    if (sample_hits) *sample_hits=gba_plan_counters.sample_hits;
    if (cache_hits) *cache_hits=gba_plan_counters.cache_hits;
    if (full_fallbacks) *full_fallbacks=gba_plan_counters.full_fallbacks;
    if (tie_fallbacks) *tie_fallbacks=gba_plan_counters.tie_fallbacks;
}

static bool inv_path_has_hint(const gba_plan_inv *inv,const char *path)
{
    if (!inv || !inv->has_hints || !path) return false;
    uint64_t hash=UINT64_C(14695981039346656037);
    for (const unsigned char *p=(const void *)path;*p;p++) hash=(hash^*p)*UINT64_C(1099511628211);
    char stem[17],hpath[256];
    snprintf(stem,sizeof stem,"%016llx",(unsigned long long)hash);
    if (bbp_path(hpath,sizeof hpath,BBP_ID_CACHE,BBP_GAME(GBA_SYSTEM_ID,stem),0,".hint-v2")>=(int)sizeof hpath)
        return true;
    return bbm_cache_path_lookup(hpath,NULL,NULL)!=0;
}

bool gba_saveid_resolve_batch(const char *path,gba_cart_id *cart_out)
{
    if (!path || !cart_out) return false;
    gba_plan_inv *inv=plan_inv;
    if (inv) {
        for (unsigned i=0;i<inv->nresolved;i++) {
            if (!strcasecmp(inv->resolved[i].path,path)) {
                *cart_out=inv->resolved[i].cart;
                gba_plan_counters.cache_hits++;
                return true;
            }
        }
        bool archive=ends_ci(path,".zip");
        bool check_hint=inv->unreadable || archive;
        if (!archive) {
            for (unsigned i=0;i<inv->nowners;i++) {
                if (strcasecmp(inv->owners[i].path,path)) continue;
                const gba_cart_id *cand=&inv->owners[i].cart;
                /* .rom-owner is keyed by exact path; verify mapped size, 192-byte header and 5-window sample
                 * (20 KiB read). Revision replacements whose header or 5 windows differ fall back to full hash
                 * so gba_legacy_foreign_proof routes them to adopt_progress; full launch always verifies whole ROM. */
                if (gba_cart_sample_matches(path,cand)) {
                    *cart_out=*cand;
                    inv_add_resolved(inv,path,cart_out,false);
                    gba_plan_counters.sample_hits++;
                    return true;
                }
                check_hint=true;   /* a replacement at a played path may already have a hint */
                break;
            }
        }
        if (check_hint && inv_path_has_hint(inv,path) && gba_cart_cached(path,cart_out)) {
            inv_add_resolved(inv,path,cart_out,false);
            gba_plan_counters.cache_hits++;
            return true;
        }
    }
    if (!gba_cart_identify(path,cart_out)) return false;
    gba_plan_counters.full_fallbacks++;
    if (inv) {
        inv_add_resolved(inv,path,cart_out,true);
        /* Keep completed reads across interrupted batches and restarts. Only this batch owns
         * the full verification. A later batch treats the on-card record as a sampled hint. */
        if (!CANCELLED()) gba_cart_remember(path,cart_out);
    }
    return true;
}

bool gba_saveid_resolve_verified(const char *path,gba_cart_id *cart_out)
{
    if (!path || !cart_out) return false;
    gba_plan_inv *inv=plan_inv;
    if (inv) {
        for (unsigned i=0;i<inv->nresolved;i++) {
            if (!strcasecmp(inv->resolved[i].path,path) && inv->resolved[i].full_verified) {
                *cart_out=inv->resolved[i].cart;
                gba_plan_counters.cache_hits++;
                return true;
            }
        }
    }
    /* Full content hash is mandatory before ANY write on behalf of a ROM (Case D):
     * a 20 KiB sample match may only skip read-only planning work. */
    if (!gba_cart_identify(path,cart_out)) return false;
    gba_plan_counters.full_fallbacks++;
    if (inv) inv_add_resolved(inv,path,cart_out,true);
    return true;
}

static bool inv_has_key(const gba_plan_inv *inv,const char *key)
{
    for (unsigned i=0;i<inv->nkeys;i++)
        if (!strcasecmp(inv->keys[i].key,key)) return true;
    return false;
}

bool gba_saveid_plan_candidate(const char *path)
{
    gba_plan_inv *inv=plan_inv;
    if (!inv) return bbm_system_has_legacy(GBA_SYSTEM_ID,true)!=BBP_LEGACY_CLEAR;
    if (inv->unreadable) return true;
    if (!inv->has_any) return false;
    for (unsigned i=0;i<inv->nowners;i++)
        if (!strcasecmp(inv->owners[i].path,path)) return true;
    gba_cart_id cart;
    bool cached=inv_path_has_hint(inv,path) && gba_cart_cached(path,&cart);
    if (cached) {
        char key[GBA_ID_LEN];
        gba_saveid_key(&cart,key);
        if (inv_has_key(inv,key)) goto candidate;
    }
    if (inv->nstems>0) {
        const char *leaf=strrchr(path,'/');
        leaf=leaf?leaf+1:path;
        const char *dot=strrchr(leaf,'.');
        char stem[128];
        snprintf(stem,sizeof stem,"%.*s",dot?(int)(dot-leaf):(int)strlen(leaf),leaf);
        for (unsigned i=0;i<inv->nstems;i++)
            if (!strcasecmp(inv->stems[i],stem)) goto candidate;
    }
    if (inv->ncodes>0) {
        unsigned char hdr[192];
        if (gba_cart_header(path,hdr)) {
            char code[5];
            for (unsigned i=0;i<4;i++) {
                unsigned char c=hdr[0xac+i];
                code[i]=((c>='A' && c<='Z') || (c>='0' && c<='9'))?(char)c:'_';
            }
            code[4]=0;
            for (unsigned i=0;i<inv->ncodes;i++)
                if (!strcmp(inv->codes[i],code)) goto candidate;
        }
    }
    return inv->orphan_keys!=0 && !cached;
candidate:
    if (cached) inv_add_resolved(inv,path,&cart,false);
    return true;
}
#endif
