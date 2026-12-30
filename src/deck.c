#include "deck.h"

void wd_deck_reset(WdDeck *d)
{
    d->count=d->attempts=d->sequence.count=d->sequence.cursor=0;
    d->duration=0;
    d->scheduled=-1;
    d->themed=d->dark=false;
    d->direction=1;
    d->prepared=d->finished=false;
    wd_timer_set(&d->timer,0);
}

bool wd_deck_add(WdDeck *d,unsigned seconds,unsigned minute,WdFit fit)
{
    if (d->sequence.count || d->count>=WD_STEPS || seconds>86400 || minute>=1440 ||
        (unsigned)fit>=WD_FIT_COUNT) return false;
    d->steps[d->count]=(WdStep){d->count+1,seconds,minute,fit};
    d->count++;
    return true;
}

static int prepare(WdDeck *d)
{
    d->prepared=d->finished=false;
    wd_timer_set(&d->timer,0);
    return wd_current(&d->sequence);
}

WdOrder wd_preset_order(int preset)
{
    if ((unsigned)preset>=WD_PRESET_COUNT) return WD_ORDER_COUNT;
    return preset>=WD_ORDER_COUNT ? WD_LOOP : (WdOrder)preset;
}

int wd_deck_start(WdDeck *d,int preset,uint32_t seed,int start,unsigned local_ms)
{
    WdOrder mode=wd_preset_order(preset);
    if (!wd_steps_valid(d->steps,d->count,mode)) return WD_NO_MEDIA;
    d->themed=preset==WD_PRESET_THEME;
    if (d->themed) {
        d->scheduled=d->dark && d->count>1 ? 1 : 0;
        if (start==-1) start=d->scheduled;
    }
    if (mode==WD_DAILY) {
        unsigned wait;
        if ((start=wd_schedule(d->steps,d->count,local_ms,&wait))<0) return WD_NO_MEDIA;
        d->scheduled=start;
    }
    if (!wd_sequence(&d->sequence,d->count,mode,seed,start)) return WD_NO_MEDIA;
    d->direction=1;
    d->attempts=0;
    return prepare(d);
}

int wd_deck_move(WdDeck *d,int direction)
{
    if (!wd_advance(&d->sequence,direction)) return WD_STAY;
    d->attempts=0;
    d->direction=direction;
    if (d->themed) d->scheduled=d->dark && d->count>1 ? 1 : 0;
    return prepare(d);
}

int wd_deck_skip(WdDeck *d)
{
    if (++d->attempts>=d->count || !wd_advance(&d->sequence,d->direction)) {
        d->finished=true;
        d->prepared=false;
        wd_timer_set(&d->timer,0);
        return WD_NO_MEDIA;
    }
    return prepare(d);
}

void wd_deck_ready(WdDeck *d,bool video,uint64_t media_ms,uint64_t now,unsigned local_ms)
{
    wd_deck_accept(d,video,media_ms,now,local_ms,0);
}

uint64_t wd_deck_duration(const WdDeck *d,bool video,uint64_t media_ms)
{
    int index=wd_current(&d->sequence);
    if (index<0 || (unsigned)index>=d->count) return 0;
    if (d->sequence.mode==WD_DAILY || d->themed) return WD_DAY;
    return wd_step_ms(d->steps[index].seconds,video,media_ms);
}

void wd_deck_accept(WdDeck *d,bool video,uint64_t media_ms,uint64_t now,unsigned local_ms,
                    unsigned played_ms)
{
    int index=wd_current(&d->sequence);
    if (index<0 || (unsigned)index>=d->count) return;
    d->attempts=0;
    d->prepared=true;
    d->duration=wd_deck_duration(d,video,media_ms);
    if (d->count<=1) { d->finished=true; return; }
    if (d->themed) return; // Sleep until a real appearance change.
    uint64_t delay=d->duration>played_ms ? d->duration-played_ms : 0;
    if (d->sequence.mode==WD_DAILY) {
        unsigned until;
        int target=wd_schedule(d->steps,d->count,local_ms,&until);
        if (target<0) { d->finished=true; return; }
        delay=target==d->scheduled ? until : 0;
    }
    wd_timer_set(&d->timer,delay);
    wd_timer_due(&d->timer,now,true);
}

int wd_deck_tick(WdDeck *d,uint64_t now,unsigned local_ms,bool active)
{
    if (!d->prepared || d->finished) return WD_STAY;
    if (d->themed) {
        int target=d->dark && d->count>1 ? 1 : 0;
        if (!active || target==d->scheduled) return WD_STAY;
        d->scheduled=target;
        if (target==wd_current(&d->sequence)) return WD_STAY;
        return wd_deck_start(d,WD_PRESET_THEME,0,target,local_ms);
    }
    if (!active) {
        wd_timer_due(&d->timer,now,false);
        return WD_STAY;
    }
    if (d->sequence.mode==WD_DAILY) {
        unsigned until;
        int target=wd_schedule(d->steps,d->count,local_ms,&until);
        if (target<0) return WD_STAY;
        if (target!=d->scheduled) return wd_deck_start(d,WD_DAILY,0,target,local_ms);
        wd_timer_set(&d->timer,until);
    }
    if (!wd_timer_due(&d->timer,now,true)) return WD_STAY;
    int next=wd_deck_move(d,1);
    if (next==WD_STAY) d->finished=true;
    return next;
}

int wd_deck_wait(const WdDeck *d,uint64_t now)
{
    if (!d->prepared || d->finished) return WD_STAY;
    // A theme event can arrive while a video is still preparing its first frame.
    if (d->themed) return (int)d->dark==d->scheduled ? WD_STAY : 0;
    if (!d->timer.running) return WD_STAY;
    uint64_t wait=wd_timer_left(&d->timer,now);
    return wait>WD_DAY ? WD_DAY : (int)wait;
}

int wd_deck_delay(const WdDeck *d,uint64_t now,unsigned fade_ms)
{
    int wait=wd_deck_wait(d,now);
    if (wait<=0 || d->themed || !fade_ms) return wait;
    if (d->sequence.mode==WD_ONCE && d->sequence.cursor+1==d->sequence.count) return wait;
    int lead=(int)wd_fade_lead(fade_ms,d->duration);
    return wait>lead ? wait-lead : 0;
}

// Call after the normal tick while visible. On success the next index belongs
// to the deck and the old deadline to the blend. The platform may now prepare
// the second decoder, keeping it paused and muted until wd_blend_start.
int wd_deck_cue(WdDeck *d,WdBlend *mix,uint64_t now,unsigned local_ms,unsigned fade_ms)
{
    if (!fade_ms || !d->prepared || d->finished || d->themed || !d->timer.running ||
        !wd_fade_lead(fade_ms,d->duration) || wd_deck_delay(d,now,fade_ms)!=0) return WD_STAY;
    uint64_t left=wd_timer_left(&d->timer,now);
    uint64_t duration=d->duration;
    int index;
    if (d->sequence.mode==WD_DAILY) {
        unsigned until;
        if (wd_schedule(d->steps,d->count,local_ms,&until)!=d->scheduled) return WD_STAY;
        unsigned boundary=(local_ms+until)%WD_DAY;
        index=wd_deck_start(d,WD_DAILY,0,-1,boundary);
        left=until;
    } else index=wd_deck_move(d,1);
    if (index>=0) wd_blend_plan(mix,fade_ms,duration,left,now);
    return index;
}
