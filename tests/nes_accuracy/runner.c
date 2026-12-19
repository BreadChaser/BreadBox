/* Headless probe through BreadBox's production libretro host. */
#include <ctype.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "retro_host.h"
#include "../../systems/nes/nes_cheat_code.h"
#include "../../systems/nes/nes_state_region.h"

static bb_retro_core core;
static const bb_system_t test_system={.abi=BB_SYSTEM_ABI,.id="nes"};
static uint64_t now,pixel_hash;
static unsigned video_frames,last_width,last_height;
static unsigned rising_samples;
static bool previous_positive;
static enum retro_pixel_format last_format;
static uint8_t last_frame[256*240*4];
static uint64_t ticks(void){return now;}
bool bb_exec_held(void){return true;}
const bb_system_t *bb_session_system(void){return &test_system;}
static void json_string(const char *value)
{
    putchar('"');
    for(const unsigned char *p=(const unsigned char *)value;*p;p++) {
        if(*p=='"' || *p=='\\')putchar('\\');
        if(*p<0x20)printf("\\u%04x",*p);else putchar(*p);
    }
    putchar('"');
}
#define BIND(field) do { *(void **)(&core.field)=dlsym(lib,"retro_" #field); if(!core.field){fprintf(stderr,"missing retro_%s\n",#field);return 2;} } while(0)
static bool video(const void *data,unsigned w,unsigned h,size_t pitch,enum retro_pixel_format format)
{
    if(!data || !w || !h || w>256 || h>240)return false;
    size_t bpp=format==RETRO_PIXEL_FORMAT_XRGB8888?4:2;
    if(format!=RETRO_PIXEL_FORMAT_RGB565 && format!=RETRO_PIXEL_FORMAT_XRGB8888)return false;
    for(unsigned y=0;y<h;y++)memcpy(last_frame+y*w*bpp,(const uint8_t *)data+y*pitch,w*bpp);
    last_width=w;last_height=h;last_format=format;video_frames++;
    return true;
}

static void count_pitch(const int16_t *pcm, size_t frames)
{
    for(size_t i=0;i<frames;i++) {
        bool positive=pcm[2*i]>0;
        rising_samples+=positive && !previous_positive;
        previous_positive=positive;
    }
}

static bool restore_file(bb_retro_host *host, const char *path)
{
    FILE *file=fopen(path,"rb");
    size_t size=core.serialize_size();
    void *bytes=malloc(size);
    bool ok=file && bytes && fread(bytes,1,size,file)==size && fgetc(file)==EOF && !ferror(file);
    if(ok && getenv("NES_RUNNER_EXPECT_REGION_REFUSAL")) {
        void *before=malloc(size), *after=malloc(size);
        ok=before && after && core.serialize(before,size) &&
           bb_nes_postcard_timing_conflict(host->av.timing.fps < 55,bytes,size) &&
           !core.unserialize(bytes,size) && core.serialize(after,size) && !memcmp(before,after,size);
        free(after);free(before);
    } else if(ok) {
        ok=bb_retro_state_load(host,bytes,size,false)==BB_STATE_OK;
    }
    if(file)fclose(file);
    free(bytes);
    return ok;
}
static void save_picture(const char *path)
{
    if(!last_width || !last_height || getenv("NES_RUNNER_NO_HASH"))return;
    uint64_t h=UINT64_C(14695981039346656037);
    for(unsigned y=0;y<last_height;y++)for(unsigned x=0;x<last_width;x++) {
        unsigned char rgb[3];
        if(last_format==RETRO_PIXEL_FORMAT_RGB565) {
            uint16_t p;memcpy(&p,last_frame+(y*last_width+x)*2,2);
            rgb[0]=(uint8_t)((((p>>11)&31)*255)/31);rgb[1]=(uint8_t)((((p>>5)&63)*255)/63);rgb[2]=(uint8_t)(((p&31)*255)/31);
        } else {
            uint32_t p;memcpy(&p,last_frame+(y*last_width+x)*4,4);
            rgb[0]=(uint8_t)(p>>16);rgb[1]=(uint8_t)(p>>8);rgb[2]=(uint8_t)p;
        }
        for(unsigned c=0;c<3;c++)h=(h^rgb[c])*UINT64_C(1099511628211);
    }
    pixel_hash=h;
    if(!path)return;
    FILE *f=fopen(path,"wb");if(!f)return;
    fprintf(f,"P6\n%u %u\n255\n",last_width,last_height);
    for(unsigned y=0;y<last_height;y++)for(unsigned x=0;x<last_width;x++) {
        unsigned char rgb[3];
        if(last_format==RETRO_PIXEL_FORMAT_RGB565) {
            uint16_t p;memcpy(&p,last_frame+(y*last_width+x)*2,2);
            rgb[0]=(uint8_t)((((p>>11)&31)*255)/31);rgb[1]=(uint8_t)((((p>>5)&63)*255)/63);rgb[2]=(uint8_t)(((p&31)*255)/31);
        } else {
            uint32_t p;memcpy(&p,last_frame+(y*last_width+x)*4,4);
            rgb[0]=(uint8_t)(p>>16);rgb[1]=(uint8_t)(p>>8);rgb[2]=(uint8_t)p;
        }
        fwrite(rgb,1,3,f);
    }
    fclose(f);
}

/* State round trip: run `window` frames from the current point twice, the second time after
 * loading a state taken at the start; every picture and the audio must match bit for bit. */
static uint64_t frame_hash(void)
{
    uint64_t h=UINT64_C(14695981039346656037);
    size_t bytes=(size_t)last_width*last_height*(last_format==RETRO_PIXEL_FORMAT_XRGB8888?4:2);
    for(size_t i=0;i<bytes;i++)h=(h^last_frame[i])*UINT64_C(1099511628211);
    return h;
}
static uint64_t window_frames[2048];
static uint32_t window_audio[2048];
static uint64_t window_state[2048];
static uint8_t *scratch_state;
static bool hash_states,serialize_failed;
static bool run_window(bb_retro_host *host,unsigned frames,uint64_t *pictures,uint32_t *audio)
{
    uint32_t held_state=12345;uint64_t h=UINT64_C(14695981039346656037);
    host->audio_hash=2166136261u;
    for(unsigned i=0;i<frames;i++) {
        held_state=held_state*1664525u+1013904223u;
        unsigned before=video_frames;
        if(!bb_retro_step(host,(held_state>>16)&0xfff) || video_frames==before)return false;
        bb_retro_pace(host);now+=16667;
        window_audio[i%2048]=host->audio_hash;
        if(hash_states){uint64_t sh=UINT64_C(14695981039346656037);size_t sn=core.serialize_size();if(!scratch_state || !core.serialize(scratch_state,sn))serialize_failed=true;
        else {
                size_t hn=sn;for(size_t k=0;k<hn;k++)sh=(sh^scratch_state[k])*UINT64_C(1099511628211);}window_state[i%2048]=sh;}
        window_frames[i%2048]=frame_hash();
        h=(h^window_frames[i%2048])*UINT64_C(1099511628211);
    }
    *pictures=h;*audio=host->audio_hash;return true;
}
static char state_detail[192];
static unsigned first_difference(const uint64_t *x,const uint64_t *y,unsigned n)
{unsigned i=0;while(i<n && i<2048 && x[i]==y[i])i++;return i;}
static int state_check(bb_retro_host *host,unsigned at,unsigned window,bool *same,size_t *size)
{
    if(window>2048)window=2048;
    for(unsigned i=0;i<at;i++){if(!bb_retro_step(host,0))return 1;bb_retro_pace(host);now+=16667;}
    size_t n=core.serialize_size();*size=n;
    uint8_t *state=malloc(n),*again=malloc(n);scratch_state=malloc(n);
    if(!state || !again || !scratch_state || !bb_retro_state_save(host,state,n,NULL))return 1;
    uint64_t p1,p2,pictures1[2048],states1[2048];uint32_t a1,a2;
    /* "av" kind: pictures and audio (serializing inside the window would replace the audio snapshot);
       "states" kind: the whole saved state after every frame */
    hash_states=getenv("NES_RUNNER_STATE_KIND") && !strcmp(getenv("NES_RUNNER_STATE_KIND"),"states");
    if(!run_window(host,window,&p1,&a1))return 1;
    memcpy(pictures1,window_frames,sizeof(pictures1));memcpy(states1,window_state,sizeof(states1));
    core.reset();
    if(bb_retro_state_load(host,state,n,false)!=BB_STATE_OK)return 1;
    bool identical_state=bb_retro_state_save(host,again,n,NULL) && !memcmp(state,again,n);
    if(!run_window(host,window,&p2,&a2))return 1;
    unsigned first_picture=first_difference(pictures1,window_frames,window);
    unsigned first_state=hash_states?first_difference(states1,window_state,window):window;
    *same=identical_state && p1==p2 && (hash_states || a1==a2) && first_state>=window && !serialize_failed;
    snprintf(state_detail,sizeof(state_detail),"state=%d pictures=%d audio=%d first_picture_difference=%u first_frame_state_difference=%u",
             identical_state,p1==p2,a1==a2,first_picture,first_state);
    free(state);free(again);free(scratch_state);scratch_state=NULL;return 0;
}

/* Robustness runs: NES_RUNNER_FUZZ=state:N or header:N mutates a saved state or the cartridge header N times.
 * Every mutated input must be refused or must run on (a damaged state also has to leave the machine usable);
 * build the core and runner with BB_NES_SAN="-fsanitize=address,undefined" to catch out-of-bounds writes. */
static uint64_t fuzz_rng=88172645463325252ull;
static unsigned fuzz_next(void){fuzz_rng^=fuzz_rng<<13;fuzz_rng^=fuzz_rng>>7;fuzz_rng^=fuzz_rng<<17;return (unsigned)(fuzz_rng>>16);}
static int fuzz_state(bb_retro_host *host,unsigned long iterations)
{
    for(unsigned i=0;i<120;i++){if(!bb_retro_step(host,0))return 1;bb_retro_pace(host);now+=16667;}
    size_t n=core.serialize_size();uint8_t *good=malloc(n),*bad=malloc(n);
    if(!good || !bad || !core.serialize(good,n))return 1;
    unsigned long accepted=0,refused=0;
    for(unsigned long it=0;it<iterations;it++) {
        memcpy(bad,good,n);size_t len=n;
        unsigned kind=fuzz_next()%8;
        if(kind==0)len=n-1-fuzz_next()%64;               /* too short */
        else if(kind==1)len=n+1+fuzz_next()%64;          /* too long */
        else {
            unsigned count=1+fuzz_next()%6;
            for(unsigned k=0;k<count;k++){
                size_t at=fuzz_next()%n;
                if(kind<4)at=fuzz_next()%(n<400?n:400);       /* headers, registers and the start */
                bad[at]=(kind==2&&k==0)?(uint8_t)(fuzz_next()%2?0xff:0x80):(uint8_t)fuzz_next();
            }
        }
        bool ok=core.unserialize(bad,len>n?n:len) && len==n;
        if(ok)accepted++;else refused++;
        unsigned frames=(it%2000==0)?600:3;
        for(unsigned f=0;f<frames;f++){if(!bb_retro_step(host,fuzz_next()&0xfff))return 1;now+=16667;}
        if(!core.unserialize(good,n))return 1;               /* the machine must still take a good state */
    }
    printf("{\"fuzz\":\"state\",\"iterations\":%lu,\"accepted\":%lu,\"refused\":%lu}\n",iterations,accepted,refused);
    free(good);free(bad);return 0;
}
static int fuzz_header(const char *path,void *rom,size_t size,const bb_retro_desc *desc,const bb_retro_services *services,unsigned long iterations)
{
    unsigned long opened=0,refused=0;uint8_t *copy=malloc(size);if(!copy)return 1;
    for(unsigned long it=0;it<iterations;it++) {
        memcpy(copy,rom,size);size_t len=size;
        unsigned count=1+fuzz_next()%3;
        for(unsigned k=0;k<count;k++){
            unsigned at=4+fuzz_next()%12;if(at==11)at=4;
            uint8_t values[]={0,1,2,3,0xff,0x80,0x10,(uint8_t)fuzz_next()};
            copy[at]=values[fuzz_next()%8];
        }
        if(fuzz_next()%8==0)len=16+fuzz_next()%(size-16);
        struct retro_game_info game={.path=path,.data=copy,.size=len};
        bb_retro_host host={0};
        if(bb_retro_open(&host,desc,services,&game)){
            opened++;host.audit_audio=true;
            for(unsigned f=0;f<3;f++){if(!bb_retro_step(&host,fuzz_next()&0xfff))break;now+=16667;}
            bb_retro_close(&host);
        } else refused++;
    }
    printf("{\"fuzz\":\"header\",\"iterations\":%lu,\"opened\":%lu,\"refused\":%lu}\n",iterations,opened,refused);
    free(copy);return 0;
}

/* Targeted damage to each block of a saved state: every case must be refused, and the machine must
 * then still accept the good state and run. */
static int fail_at(int line){fprintf(stderr,"runner.c:%d: unexpected failure\n",line);return 1;}
static int hostile_state(bb_retro_host *host)
{
    for(unsigned i=0;i<30;i++){if(!bb_retro_step(host,0))return fail_at(__LINE__);bb_retro_pace(host);now+=16667;}
    size_t n=core.serialize_size();uint8_t *good=malloc(n),*bad=malloc(n);
    if(!good || !bad || !core.serialize(good,n))return fail_at(__LINE__);
    unsigned cases=0,wrongly_accepted=0;
    static const uint32_t sizes[]={0,1,0x7ff,0x801,0x2001,0x8000,0x10000,0x7fffffff,0x80000000u,0xffffffffu};
    for(size_t at=8;at+8<=n;){
        uint32_t size;memcpy(&size,good+at+4,4);
        if(!memcmp(good+at,"gend",4))break;                /* the end marker carries no data */
        for(unsigned s=0;s<sizeof sizes/sizeof *sizes;s++){
            if(sizes[s]==size)continue;
            memcpy(bad,good,n);memcpy(bad+at+4,&sizes[s],4);
            cases++;if(core.unserialize(bad,n)){wrongly_accepted++;fprintf(stderr,"accepted: block %.4s size %#x\n",good+at,sizes[s]);}
            if(!core.unserialize(good,n))return fail_at(__LINE__);
        }
        memcpy(bad,good,n);memcpy(bad+at,"XXXX",4);cases++;if(core.unserialize(bad,n)){wrongly_accepted++;fprintf(stderr,"accepted: block %.4s renamed\n",good+at);}
        if(!core.unserialize(good,n))return fail_at(__LINE__);
        if(size>n || at+8+size>n)break;
        at+=8+size;
    }
    for(size_t cut=1;cut<n;cut+=n/97+1){cases++;if(core.unserialize(good,cut)){wrongly_accepted++;fprintf(stderr,"accepted: cut at %zu\n",cut);}}
    /* PPU fine scroll 255 and other register bytes must be taken in range, not refused or trusted */
    for(unsigned k=0;k<2;k++){
        memcpy(bad,good,n);
        for(size_t at=8;at+8<=n;at+=8+(*(uint32_t *)(good+at+4)))
            if(!memcmp(good+at,"PPUR",4)){bad[at+8+10]=255;break;}   /* pixel_x */
        if(!core.unserialize(bad,n))return fail_at(__LINE__);
        for(unsigned f=0;f<3;f++){if(!bb_retro_step(host,0))return fail_at(__LINE__);now+=16667;}
        if(!core.unserialize(good,n))return fail_at(__LINE__);
    }
    for(unsigned f=0;f<10;f++){if(!bb_retro_step(host,0))return fail_at(__LINE__);now+=16667;}
    printf("{\"hostile\":\"state\",\"cases\":%u,\"wrongly_accepted\":%u}\n",cases,wrongly_accepted);
    free(good);free(bad);return wrongly_accepted?1:0;
}
int main(int argc,char **argv)
{
    if(argc!=4){fprintf(stderr,"usage: runner CORE.so ROM.nes FRAMES\n");return 2;}
    char *end=NULL;unsigned long max_frames=strtoul(argv[3],&end,10);
    if(!max_frames || !end || *end)return 2;
    void *lib=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if(!lib){fprintf(stderr,"dlopen: %s\n",dlerror());return 2;}
    BIND(set_environment);BIND(set_video_refresh);BIND(set_audio_sample);BIND(set_audio_sample_batch);
    BIND(set_input_poll);BIND(set_input_state);BIND(init);BIND(deinit);BIND(run);BIND(reset);
    BIND(unload_game);BIND(load_game);BIND(get_system_info);BIND(get_system_av_info);
    BIND(get_memory_data);BIND(get_memory_size);BIND(serialize_size);BIND(serialize);BIND(unserialize);
    void (*cheat_set)(unsigned,bool,const char *)=NULL;*(void **)(&cheat_set)=dlsym(lib,"retro_cheat_set");
    FILE *f=fopen(argv[2],"rb");if(!f){perror(argv[2]);return 2;}
    if(fseek(f,0,SEEK_END)){fclose(f);return 2;}long size=ftell(f);
    if(size<16 || fseek(f,0,SEEK_SET)){fclose(f);return 2;}
    void *rom=malloc((size_t)size);if(!rom || fread(rom,1,(size_t)size,f)!=(size_t)size){fclose(f);return 2;}fclose(f);
    bb_retro_desc desc={.system=&test_system,.core=&core,.system_dir=".",.save_dir=".",.max_width=256,.max_height=240,.common_settings=true};
    const struct retro_variable variables[]={{"quicknes_pal_hint",getenv("NES_RUNNER_REGION")},{NULL,NULL}};
    if(variables[0].value)desc.variables=variables;
    bb_retro_services services={.ticks=ticks,.ticks_per_second=1000000,.video=video};
    if(getenv("NES_RUNNER_PITCH"))services.audio=count_pitch;
    struct retro_game_info game={.path=argv[2],.data=rom,.size=(size_t)size};
    bb_retro_host host={0};
    if(!bb_retro_open(&host,&desc,&services,&game)){fprintf(stderr,"open failed: %s\n",argv[2]);free(rom);return 1;}
    const char *restore=getenv("NES_RUNNER_STATE_IN");
    if(restore && !restore_file(&host,restore)){
        bb_retro_close(&host);free(rom);dlclose(lib);return 1;
    }
    if(getenv("NES_RUNNER_FUZZ") && !strncmp(getenv("NES_RUNNER_FUZZ"),"header:",7)) {
        bb_retro_close(&host);
        int rc=fuzz_header(argv[2],rom,(size_t)size,&desc,&services,strtoul(getenv("NES_RUNNER_FUZZ")+7,NULL,10));
        free(rom);dlclose(lib);return rc;
    }
    host.audit_audio=true;
    if(getenv("NES_RUNNER_FUZZ") && !strcmp(getenv("NES_RUNNER_FUZZ"),"hostile")) {
        int rc=hostile_state(&host);
        bb_retro_close(&host);free(rom);dlclose(lib);return rc;
    }
    if(getenv("NES_RUNNER_FUZZ") && !strncmp(getenv("NES_RUNNER_FUZZ"),"state:",6)) {
        int rc=fuzz_state(&host,strtoul(getenv("NES_RUNNER_FUZZ")+6,NULL,10));
        bb_retro_close(&host);free(rom);dlclose(lib);return rc;
    }
    for(unsigned i=0;i<BB_NES_CHEAT_SLOTS;i++) {
        char name[32];snprintf(name,sizeof name,"NES_RUNNER_CHEAT%u",i);
        const char *code=getenv(name);if(code && cheat_set)cheat_set(i,true,code);
    }
    if(getenv("NES_RUNNER_STATE_AT")) {
        bool same=false;size_t size=0;
        int rc=state_check(&host,(unsigned)strtoul(getenv("NES_RUNNER_STATE_AT"),NULL,10),
                           (unsigned)strtoul(getenv("NES_RUNNER_STATE_FRAMES")?getenv("NES_RUNNER_STATE_FRAMES"):"600",NULL,10),&same,&size);
        printf("{\"state_check\":%s,\"state_bytes\":%zu,\"detail\":\"%s\"}\n",rc==0&&same?"true":"false",size,state_detail);
        bb_retro_close(&host);free(rom);dlclose(lib);return rc==0&&same?0:1;
    }
    size_t ram_size=core.get_memory_size(RETRO_MEMORY_SAVE_RAM);
    uint8_t *ram=core.get_memory_data(RETRO_MEMORY_SAVE_RAM);
    unsigned completed=0,reset_at=0;bool reset_sent=false,signature=false;
    for(;completed<max_frames;completed++) {
        if(!bb_retro_step(&host,0))break;
        bb_retro_pace(&host);
        now+=16667;
        if(ram && ram_size>4 && ram[1]==0xde && ram[2]==0xb0 && ram[3]==0x61) {
            signature=true;
            if(ram[0]==0x81 && !reset_sent){if(!reset_at)reset_at=completed+8;else if(completed>=reset_at){core.reset();reset_sent=true;}}
            else if(ram[0]<0x80)break;
            if(ram[0]!=0x81){reset_sent=false;reset_at=0;}
        }
    }
    unsigned status=ram && ram_size?ram[0]:0xff;char message[97]={0};
    if(signature && ram && ram_size>4){size_t n=ram_size-4;if(n>sizeof(message)-1)n=sizeof(message)-1;for(size_t i=0;i<n;i++){unsigned char c=ram[4+i];if(!c)break;message[i]=isprint(c)?(char)c:' ';}}
    if(getenv("NES_RUNNER_STATE_OUT")){size_t sn=core.serialize_size();uint8_t *sb=malloc(sn);FILE *so=fopen(getenv("NES_RUNNER_STATE_OUT"),"wb");if(sb && so && core.serialize(sb,sn))fwrite(sb,1,sn,so);if(so)fclose(so);free(sb);}
    const char *frame_path=getenv("NES_RUNNER_FRAME");save_picture(frame_path);
    printf("{\"frames\":%u,\"signature\":%s,\"status\":%u,\"ram_bytes\":%zu,\"save_ram_byte0\":%u,\"result\":",
           completed,signature?"true":"false",status,ram_size,
           ram && ram_size ? ram[0] : 0);
    json_string(message);
    printf(",\"sram\":\"");for(size_t i=0;ram && i<ram_size && i<8;i++)printf("%02x",ram[i]);printf("\",\"video_frames\":%u,\"height\":%u,\"fps\":%.8f,\"sample_rate\":%.0f,\"audio_rises\":%u,\"pixel_hash\":\"%016" PRIx64 "\",\"state_bytes\":%zu,\"audio_frames\":%" PRIu64 ",\"audio_nonzero\":%" PRIu64 ",\"audio_hash\":\"%08" PRIx32 "\"}\n",
           video_frames,last_height,host.av.timing.fps,host.av.timing.sample_rate,rising_samples,
           pixel_hash,core.serialize_size(),host.audio_frames,host.audio_nonzero,host.audio_hash);
    bb_retro_close(&host);free(rom);dlclose(lib);return 0;
}
