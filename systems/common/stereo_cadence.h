#ifndef BB_STEREO_CADENCE_H
#define BB_STEREO_CADENCE_H
#include <stdbool.h>
#include <stdint.h>

/* Rolling medians reject SD/scheduling spikes without retaining a peak forever. */
typedef struct { uint64_t values[60]; unsigned count, next; } gba_costs;
static inline void gba_cost_add(gba_costs *c, uint64_t value)
{
    c->values[c->next]=value;c->next=(c->next+1)%60;
    if(c->count<60) c->count++;
}
static inline uint64_t gba_cost_median(const gba_costs *c)
{
    uint64_t v[60];
    for(unsigned i=0;i<c->count;i++) {
        unsigned j=i;v[i]=c->values[i];
        while(j && v[j]<v[j-1]) {uint64_t t=v[j];v[j]=v[j-1];v[j-1]=t;j--;}
    }
    return c->count?v[c->count/2]:0;
}
/* A 30-picture pair includes one complete CPU/audio-only frame. */
static inline unsigned gba_stereo_mode(uint64_t mono, uint64_t extra,
    uint64_t present, uint64_t skipped, uint64_t frame, uint64_t margin)
{
    if(!mono) return 0;
    if(mono+extra+present+margin<frame) return 60;
    if(mono+extra+present+skipped+2*margin<2*frame) return 30;
    return 0;
}
/* Once stereo starts, budget pressure only lowers picture cadence. Latch the
 * lower cadence until an explicit user restart; never oscillate via mono. */
static inline unsigned gba_stereo_latch(unsigned current, unsigned predicted)
{
    return current==30 || predicted!=60 ? 30 : 60;
}
/* Only the picture cadence changes; the caller always runs retro_run.
 * Lateness cannot reject just the right eye: the left is displaced too. */
static inline bool gba_stereo_draw(unsigned mode, unsigned *phase,
    bool late, bool force, bool *skip)
{
    (void)late; (void)force;
    if(mode==30 && ((*phase)++&1)) *skip=true;
    return mode && !*skip;
}
/* Keep the calibration and review schedule identical across systems. */
enum { BB_STEREO_CALIBRATION = 30, BB_STEREO_REVIEW = 180 };
/* Keep the conditions at their call sites so the shipping GBA build
 * retains the same register allocation and branch layout. */
#define BB_STEREO_REVIEW_DUE(mono, mode, review) \
    ((mono).count >= BB_STEREO_CALIBRATION && (!(mode) || !(review)))
#define BB_STEREO_SKIPPED_COST(skipped, mono) \
    ((skipped).count ? gba_cost_median(&(skipped)) : (mono))
#define BB_STEREO_ADVANCE_REVIEW(review) \
    do { if(review) --(review); } while(0)
#define BB_STEREO_SAMPLE_RUN(mono, skipped, cost, skip, paired) \
    do { \
        if(skip) gba_cost_add(&(skipped), (cost)); \
        else if(!(paired)) gba_cost_add(&(mono), (cost)); \
    } while(0)

typedef struct { unsigned shown, mono, late, rejected; } bb_stereo_tally;

static inline void bb_stereo_tally_picture(bb_stereo_tally *tally, bool requested, bool paired)
{
    tally->shown += paired;
    tally->mono += !paired;
    tally->rejected += requested && !paired;
}

static inline unsigned bb_stereo_review_mode(unsigned mode, uint64_t mono, uint64_t extra,
    uint64_t present, uint64_t skipped, uint64_t frame, uint64_t margin)
{
    return gba_stereo_latch(mode, gba_stereo_mode(mono, extra, present, skipped, frame, margin));
}
#endif
