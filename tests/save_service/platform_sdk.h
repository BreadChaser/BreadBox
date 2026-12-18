/* Platform calls used by the linked save controller. */
#include <stdbool.h>
#include <stdint.h>
bool aptShouldClose(void);
bool gspHasGpuRight(void);
void svcSleepThread(int64_t ns);

#ifdef BB_SAVE_CLOSE_TEST
#include "writer_sdk.h"
bool envIsHomebrew(void);
Thread threadGetCurrent(void);
static inline int LightEvent_WaitTimeout(LightEvent *e,int64_t timeout)
{
 struct timespec until;
 clock_gettime(CLOCK_REALTIME,&until);
 until.tv_sec+=timeout/1000000000;
 until.tv_nsec+=timeout%1000000000;
 if(until.tv_nsec>=1000000000){until.tv_sec++;until.tv_nsec-=1000000000;}
 pthread_mutex_lock(&e->lock);
 int result=0;
 while(!e->signaled && !result)result=pthread_cond_timedwait(&e->cond,&e->lock,&until);
 if(e->signaled){e->signaled=0;result=0;}
 pthread_mutex_unlock(&e->lock);
 return result;
}
#endif
