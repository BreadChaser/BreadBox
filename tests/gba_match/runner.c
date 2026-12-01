/* A process-isolated libretro recorder. Outputs are raw, before presentation. */
#include <libretro.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

static unsigned frame, mask, format = RETRO_PIXEL_FORMAT_0RGB1555;
static unsigned picture[240 * 160], callbacks, audio_count;
static int16_t ring[65536];
static uint64_t audio_rails[2], audio_total;
static unsigned audio_peak;

static const char *out, *system_dir;
static FILE *trace, *io_trace;
static unsigned io_count;
static int timing_trace;
static void io_event(unsigned op,unsigned address,unsigned value,unsigned pc,unsigned cycles,unsigned line) {
    if(address<0x120 || address>0x15a) {
        if(!timing_trace || !op || !(address==0 || address==4 ||
           (address>=0x100 && address<=0x10e) || address==0x200 ||
           address==0x202 || address==0x208)) return;
    }
    if(io_count++<250000) fprintf(io_trace,"%u,%u,%04x,%04x,%08x,%u,%u\n",frame,op,address,value,pc,cycles,line);
}
static void fail(const char *s) { perror(s); exit(2); }
static FILE *output(const char *suffix) {
    char path[4096];
    if (snprintf(path,sizeof(path),"%s/%s",out,suffix)>=(int)sizeof(path)) exit(2);
    FILE *f=fopen(path,"wb"); if(!f) fail(path); return f;
}
static void log_message(enum retro_log_level level,const char *fmt,...) {
    (void)level; va_list ap; va_start(ap,fmt); vfprintf(stderr,fmt,ap); va_end(ap);
}
static bool environment(unsigned cmd,void *p) {
    if(cmd==RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY || cmd==RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY) {
        *(const char **)p=system_dir; return true;
    }
    if(cmd==RETRO_ENVIRONMENT_GET_LOG_INTERFACE) {
        ((struct retro_log_callback *)p)->log=log_message; return true;
    }
    if(cmd==RETRO_ENVIRONMENT_SET_PIXEL_FORMAT) { format=*(unsigned *)p; return format<=2; }
    if(cmd==RETRO_ENVIRONMENT_GET_CAN_DUPE) { *(bool *)p=true; return true; }
    if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE) { *(bool *)p=false; return true; }
    if(cmd==RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION) { *(unsigned *)p=0; return true; }
    if(cmd!=RETRO_ENVIRONMENT_GET_VARIABLE) return false;
    struct retro_variable *v=p; v->value=NULL;
    const char *options[][2]={
        {"gpsp_drc","disabled"},{"gpsp_bios","auto"},{"gpsp_boot_mode","game"},
        {"gpsp_sound_rate","32768"},{"gpsp_frameskip","disabled"},
        {"gpsp_rtc_time_source","system"},{"gpsp_rtc","auto"},
        {"gpsp_color_correction","disabled"},{"gpsp_frame_mixing","disabled"},
        {"gpsp_serial","disabled"},{"gpsp_rumble","disabled"},
        {"mgba_use_bios","ON"},{"mgba_skip_bios","ON"},
        {"mgba_color_correction","OFF"},{"mgba_interframe_blending","OFF"},
        {"mgba_frameskip","disabled"},{"mgba_idle_optimization","Remove Known"}
    };
    for(unsigned i=0;i<sizeof(options)/sizeof(*options);i++)
        if(!strcmp(v->key,options[i][0])) v->value=options[i][1];
    return v->value!=NULL;
}
static void video(const void *data,unsigned w,unsigned h,size_t pitch) {
    if(!data) return;
    if(w!=240 || h!=160) { fprintf(stderr,"Unexpected size %ux%u\n",w,h); exit(3); }
    callbacks++;
    for(unsigned y=0;y<h;y++) for(unsigned x=0;x<w;x++) {
        const unsigned char *row=(const unsigned char *)data+y*pitch;
        unsigned c=format==RETRO_PIXEL_FORMAT_XRGB8888?((const uint32_t *)row)[x]:((const uint16_t *)row)[x];
        unsigned r,g,b;
        if(format==RETRO_PIXEL_FORMAT_XRGB8888) { r=c>>16&255;g=c>>8&255;b=c&255; }
        else {
            r=c>>(format==RETRO_PIXEL_FORMAT_RGB565?11:10)&31;
            g=c>>5&(format==RETRO_PIXEL_FORMAT_RGB565?63:31);b=c&31;
            r=(r<<3)|(r>>2); b=(b<<3)|(b>>2);
            g=format==RETRO_PIXEL_FORMAT_RGB565?(g<<2)|(g>>4):(g<<3)|(g>>2);
        }
        picture[y*240+x]=r<<16|g<<8|b;
    }
}
static size_t audio(const int16_t *data,size_t n) {
    for(size_t i=0;i<n*2;i++) {
        int value=data[i];
        audio_rails[i&1] += value==32767 || value==-32768;
        unsigned magnitude=value<0?(unsigned)-value:(unsigned)value;
        if(magnitude>audio_peak) audio_peak=magnitude;
        ring[audio_count++%65536]=data[i];
    }
    audio_total+=n; return n;
}
static void sample(int16_t l,int16_t r) { int16_t p[]={l,r}; audio(p,1); }
static void poll(void) {}
static int16_t input(unsigned port,unsigned device,unsigned index,unsigned id) {
    (void)device; if(port || index) return 0;
    if(id==RETRO_DEVICE_ID_JOYPAD_MASK) return (int16_t)mask;
    return id<16?(int16_t)((mask>>id)&1):0;
}
static void capture(void) {
    char name[80]; snprintf(name,sizeof(name),"%06u.ppm",frame); FILE *f=output(name);
    fprintf(f,"P6\n240 160\n255\n");
    for(unsigned i=0;i<240*160;i++) { unsigned c=picture[i]; fputc(c>>16,f);fputc(c>>8,f);fputc(c,f); } fclose(f);
    snprintf(name,sizeof(name),"%06u.pcm",frame); f=output(name);
    unsigned n=audio_count<65536?audio_count:65536;
    for(unsigned i=audio_count-n;i<audio_count;i++) { uint16_t v=(uint16_t)ring[i%65536]; fputc(v&255,f);fputc(v>>8,f); }
    fclose(f);
}
#define LOAD(name) __typeof__(&name) call_##name=dlsym(core,#name); if(!call_##name) fail(#name)
int main(int argc,char **argv) {
    if(argc!=8) { fprintf(stderr,"runner CORE ROM SCRIPT FRAMES CAPTURES OUTPUT SYSTEM_DIR\n"); return 2; }
    out=argv[6];system_dir=argv[7]; unsigned frames=strtoul(argv[4],NULL,10);
    if(!frames || frames>1000000) return 2;
    unsigned *keys=calloc(frames,sizeof(*keys)); unsigned char *captures=calloc(frames,1);
    if(!keys || !captures) fail("calloc");
    FILE *f=fopen(argv[3],"r"); if(!f) fail(argv[3]); unsigned a,b,k;
    while(fscanf(f,"%u %u %x",&a,&b,&k)==3) {
        if(a>=b || b>frames || k>65535) return 2;
        for(unsigned i=a;i<b;i++) keys[i]=k;
    }
    if(!feof(f)) return 2; fclose(f);
    char *list=strdup(argv[5]), *s=strtok(list,",");
    while(s) { char *end; unsigned long n=strtoul(s,&end,10); if(*end || n>=frames) return 2; captures[n]=1;s=strtok(NULL,","); } free(list);
    void *core=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL); if(!core) { fprintf(stderr,"%s\n",dlerror());return 2; }
    LOAD(retro_set_environment);LOAD(retro_set_video_refresh);LOAD(retro_set_audio_sample_batch);
    LOAD(retro_set_audio_sample);LOAD(retro_set_input_poll);LOAD(retro_set_input_state);
    LOAD(retro_init);LOAD(retro_get_system_info);LOAD(retro_load_game);LOAD(retro_run);
    LOAD(retro_get_system_av_info);LOAD(retro_get_memory_size);LOAD(retro_get_memory_data);
    LOAD(retro_unload_game);LOAD(retro_deinit);
    void (*get_clips)(unsigned long long *,unsigned long long *,unsigned long long *)=dlsym(core,"retro_test_get_audio_clips");
    FILE *clip_trace=NULL;
    if(get_clips) { clip_trace=output("clipping.csv");fprintf(clip_trace,"frame,positive,negative,samples\n"); }
    void (*set_trace)(void (*)(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned))=dlsym(core,"retro_test_set_io_trace");
    timing_trace=getenv("GBA_MATCH_TRACE_TIMING")!=NULL;
    if(set_trace) { io_trace=output("io.csv");fprintf(io_trace,"frame,write,address,value,pc,cycles,vcount\n");set_trace(io_event); }
    call_retro_set_environment(environment);call_retro_set_video_refresh(video);
    call_retro_set_audio_sample_batch(audio);call_retro_set_audio_sample(sample);
    call_retro_set_input_poll(poll);call_retro_set_input_state(input);call_retro_init();
    struct retro_system_info info;call_retro_get_system_info(&info);
    printf("%s %s\n",info.library_name,info.library_version);fflush(stdout);
    f=fopen(argv[2],"rb");if(!f)fail(argv[2]);fseek(f,0,SEEK_END);long bytes=ftell(f);
    if(bytes<192 || bytes>32*1024*1024) return 2;
    rewind(f);void *rom=malloc(bytes);if(!rom || fread(rom,1,bytes,f)!=(size_t)bytes) return 2;fclose(f);
    struct retro_game_info game={.path=argv[2],.data=rom,.size=(size_t)bytes};
    if(!call_retro_load_game(&game)) return 3;
    const char *battery=getenv("GBA_MATCH_BATTERY");
    if(battery) {
        size_t size=call_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
        void *data=call_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
        f=fopen(battery,"rb");if(!f)fail(battery);
        if(!size || !data || fread(data,1,size,f)!=size || fgetc(f)!=EOF) {
            fprintf(stderr,"Battery size must match core save memory (%zu bytes)\n",size);return 2;
        }
        fclose(f);
    }
    struct retro_system_av_info av;call_retro_get_system_av_info(&av);
    f=output("av.txt");fprintf(f,"%.12f %.12f\n",av.timing.fps,av.timing.sample_rate);fclose(f);
    trace=output("trace.csv");fprintf(trace,"frame,input,picture_hash,callbacks,audio_samples\n");
    for(frame=0;frame<frames;frame++) {
        mask=keys[frame];call_retro_run();uint64_t hash=14695981039346656037ull;
        for(unsigned i=0;i<240*160;i++) hash=(hash^picture[i])*1099511628211ull;
        fprintf(trace,"%u,%u,%016llx,%u,%u\n",frame,mask,(unsigned long long)hash,callbacks,audio_count/2);
        if(captures[frame]) capture();
        if(get_clips) {
            unsigned long long positive,negative,total;get_clips(&positive,&negative,&total);
            fprintf(clip_trace,"%u,%llu,%llu,%llu\n",frame,positive,negative,total);
        }
    }
    fclose(trace);
    if(clip_trace) fclose(clip_trace);
    if(get_clips) {
        unsigned long long positive,negative,total;get_clips(&positive,&negative,&total);
        f=output("mixer-clips.json");
        fprintf(f,"{\"positive\":%llu,\"negative\":%llu,\"samples\":%llu}\n",positive,negative,total);fclose(f);
    }
    f=output("audio-stats.json");
    fprintf(f,"{\"sample_pairs\":%llu,\"rail_samples\":[%llu,%llu],\"peak\":%u}\n",
            (unsigned long long)audio_total,(unsigned long long)audio_rails[0],
            (unsigned long long)audio_rails[1],audio_peak);fclose(f);
    f=output("battery.sav");size_t n=call_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    void *save=call_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if(n && (!save || fwrite(save,1,n,f)!=n)) return 2;fclose(f);
    if(io_trace) { set_trace(NULL);fprintf(io_trace,"# events=%u limit=250000\n",io_count);fclose(io_trace); }
    call_retro_unload_game();call_retro_deinit();free(rom);free(keys);free(captures);dlclose(core);return 0;
}
