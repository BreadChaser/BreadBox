#include "save_writer.h"
#include "cold_code.h"
#ifdef SAVE_WRITER_TEST
#include "writer_sdk.h"
#else
#include <3ds.h>
#endif
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
#include "bb_platform.h"
#endif
#include <stdlib.h>
#include <string.h>

#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
typedef struct { save_write_fn write; const void *snapshot; bool ok; } write_now_job;

static BB_MENU_CODE void write_now_on_close(void *arg)
{
    write_now_job *j=arg;
    j->ok=j->write(j->snapshot);
}
#endif

BB_MENU_CODE bool save_writer_write_now(save_write_fn write,const void *snapshot)
{
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
    write_now_job job={.write=write,.snapshot=snapshot};
    if(bb_platform_try_close_save(write_now_on_close,&job))return job.ok;
#endif
    return write(snapshot);
}

struct save_writer {
    LightLock lock;
    LightEvent wake, done;
    Thread thread;
    size_t bytes;
    save_write_fn write;
    bool pending, busy, stopping, valid, ok;
    unsigned char *next, *active;
};

static void writer_main(void *arg)
{
    save_writer *w=arg;
    for(;;) {
        LightLock_Lock(&w->lock);
        if(!w->pending) {
            bool stop=w->stopping;
            LightLock_Unlock(&w->lock);
            if(stop)break;
            LightEvent_Wait(&w->wake);
            continue;
        }
        memcpy(w->active,w->next,w->bytes);
        w->pending=false;w->busy=true;w->valid=true;
        LightLock_Unlock(&w->lock);
        bool ok=w->write(w->active);
        LightLock_Lock(&w->lock);
        __atomic_store_n(&w->ok,ok,__ATOMIC_RELAXED);
        w->busy=false;
        LightEvent_Signal(&w->done);
        LightLock_Unlock(&w->lock);
    }
}

save_writer *save_writer_start(size_t bytes,save_write_fn write,int core)
{
    save_writer *w=calloc(1,sizeof(*w));
    if(!w)return NULL;
    w->next=malloc(bytes);w->active=malloc(bytes);
    if(!w->next || !w->active)goto fail;
    w->bytes=bytes;w->write=write;w->ok=true;
    LightLock_Init(&w->lock);
    LightEvent_Init(&w->wake,RESET_ONESHOT);
    LightEvent_Init(&w->done,RESET_ONESHOT);
    /* Priority 0x30 is below the main thread. Core 1 gets the normal syscore
     * share on Old; core 2 is an application core on New. Never raise MaxCpu. */
    w->thread=threadCreate(writer_main,w,32*1024,0x30,core,false);
    if(w->thread)return w;
fail:
    free(w->next);free(w->active);free(w);return NULL;
}

void save_writer_submit(save_writer *w,const void *snapshot)
{
    LightLock_Lock(&w->lock);
    /* Compare only immutable snapshots, never worker-owned durable metadata.
     * A failed attempt is retried even when its bytes have not changed. */
    const void *last=w->pending?w->next:w->active;
    if((w->pending || (w->valid && (w->busy || __atomic_load_n(&w->ok,__ATOMIC_RELAXED)))) &&
       !memcmp(last,snapshot,w->bytes)) {
        LightLock_Unlock(&w->lock);return;
    }
    memcpy(w->next,snapshot,w->bytes);w->pending=true;
    LightEvent_Signal(&w->wake);
    LightLock_Unlock(&w->lock);
}

typedef struct { save_writer *writer; bool ok; } flush_wait;

/* A timed-out worker keeps its immutable copies until the CIA process ends. */
static BB_MENU_CODE bool flush_step(void *arg,uint64_t timeout)
{
    flush_wait *wait=arg;
    save_writer *w=wait->writer;
    LightLock_Lock(&w->lock);
    bool done=!w->pending && !w->busy;
    if(done)wait->ok=__atomic_load_n(&w->ok,__ATOMIC_RELAXED);
    else LightEvent_Clear(&w->done);
    LightLock_Unlock(&w->lock);
    if(done)return true;
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
    if(timeout!=UINT64_MAX){(void)LightEvent_WaitTimeout(&w->done,timeout);return false;}
#else
    (void)timeout;
#endif
    LightEvent_Wait(&w->done);
    return false;
}

bool save_writer_flush(save_writer *w)
{
    flush_wait wait={.writer=w};
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
    if(bb_platform_watch_close(flush_step,&wait))return wait.ok;
#endif
    while(!flush_step(&wait,UINT64_MAX)){}
    return wait.ok;
}
bool save_writer_idle(save_writer *w)
{
    LightLock_Lock(&w->lock);
    bool idle=!w->pending && !w->busy;
    if(!idle)LightEvent_Clear(&w->done);
    LightLock_Unlock(&w->lock);
    return idle;
}
bool save_writer_failed(save_writer *w)
{
    /* The frame loop only needs the last result. Flush and submit still
     * take the lock to read it together with the rest of the writer state. */
    return !__atomic_load_n(&w->ok,__ATOMIC_RELAXED);
}
void save_writer_stop(save_writer *w)
{
    if(!w)return;
    save_writer_flush(w);
    LightLock_Lock(&w->lock);w->stopping=true;LightEvent_Signal(&w->wake);LightLock_Unlock(&w->lock);
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
    bb_platform_join_save(w->thread);
#else
    threadJoin(w->thread,U64_MAX);
#endif
    threadFree(w->thread);
    free(w->next);free(w->active);free(w);
}
