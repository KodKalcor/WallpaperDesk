#include "deck.h"

void wd_deck_reset(WdDeck *d)
{
    d->count=d->attempts=d->sequence.count=d->sequence.cursor=0;
    d->duration=0;
    d->playhead=(WdPlayhead){};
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
    d->playhead=(WdPlayhead){played_ms,now,true};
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

uint64_t wd_deck_position(const WdDeck *d,uint64_t now)
{
    const WdPlayhead *p=&d->playhead;
    if (!p->running || now<=p->since) return p->position_ms;
    uint64_t ms=now-p->since;
    return UINT64_MAX-p->position_ms<ms ? UINT64_MAX : p->position_ms+ms;
}

static void track(WdDeck *d,uint64_t now,bool active)
{
    if (active==d->playhead.running) return;
    d->playhead=(WdPlayhead){wd_deck_position(d,now),now,active};
}

int wd_deck_tick(WdDeck *d,uint64_t now,unsigned local_ms,bool active)
{
    if (d->prepared) track(d,now,active);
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

static void remember(WdTransition *t,const WdDeck *d)
{
    t->origin=d->sequence;
    t->clock=d->timer;
    t->scheduled=d->scheduled;
    t->direction=d->direction;
    t->finished=d->finished;
    t->primed=t->early=false;
}

static int quick(WdTransition *t,int target,uint64_t now,unsigned fade_ms)
{
    if (target>=0) {
        unsigned span=fade_ms<WD_FADE_MANUAL ? fade_ms : WD_FADE_MANUAL;
        wd_blend_plan(&t->blend,span,WD_DAY,0,now);
        t->active=true;
    }
    return target;
}

void wd_transition_cancel(WdTransition *t,WdDeck *d)
{
    if (!t->active) return;
    d->sequence=t->origin;
    d->timer=t->clock;
    d->scheduled=t->scheduled;
    d->direction=t->direction;
    d->finished=t->finished;
    d->attempts=0;
    d->prepared=true;
    t->active=false;
}

int wd_transition_tick(WdTransition *t,WdDeck *d,uint64_t now,unsigned local_ms,
                       bool active,unsigned fade_ms)
{
    if (t->active) {
        track(d,now,active);
        wd_timer_due(&t->blend.end,now,active);
        wd_timer_due(&t->clock,now,active);
        return WD_STAY;
    }
    if (!active || !d->prepared || d->finished) return wd_deck_tick(d,now,local_ms,active);
    remember(t,d);
    int target=wd_deck_tick(d,now,local_ms,true);
    if (target>=0) return quick(t,target,now,fade_ms);
    t->clock=d->timer;
    target=wd_deck_cue(d,&t->blend,now,local_ms,fade_ms);
    if (target>=0) t->active=t->early=true;
    return target;
}

int wd_transition_move(WdTransition *t,WdDeck *d,uint64_t now,int direction,unsigned fade_ms)
{
    if (!d->prepared || d->count<=1 || t->active) return WD_STAY;
    remember(t,d);
    return quick(t,wd_deck_move(d,direction),now,fade_ms);
}

void wd_transition_ready(WdTransition *t,const WdDeck *d,uint64_t now,bool video,
                         uint64_t media_ms,bool outgoing_photo)
{
    if (!t->active || t->primed) return;
    t->video=video;
    t->media_ms=media_ms;
    t->primed=true;
    WdBlend *mix=&t->blend;
    wd_blend_limit(mix,wd_deck_duration(d,video,media_ms));
    if (t->early && d->sequence.mode!=WD_DAILY) wd_blend_allow_late(mix,now,outgoing_photo);
}

int wd_transition_delay(const WdTransition *t,const WdDeck *d,uint64_t now,unsigned fade_ms)
{
    if (!t->active) return wd_deck_delay(d,now,fade_ms);
    return t->primed ? wd_blend_wait(&t->blend,now) : WD_STAY;
}

// The same Q16 amount drives source-over opacity and both sound gains.
// Returning WD_STAY lets the caller sleep until the decoder or timer signals.
int wd_transition_weight(WdTransition *t,uint64_t now)
{
    if (!t->active || !t->primed) return WD_STAY;
    if (!t->blend.started && !wd_blend_start(&t->blend,now)) return WD_STAY;
    return (int)wd_blend_weight(&t->blend,now);
}

void wd_transition_commit(WdTransition *t,WdDeck *d,uint64_t now,unsigned local_ms)
{
    if (!t->active || !t->primed) return;
    unsigned played=t->blend.started ? t->blend.span : 0;
    if (played) {
        uint64_t left=wd_timer_left(&t->blend.end,now);
        played=played>left ? played-(unsigned)left : 0;
        // The new movie keeps playing between its last blend frame and
        // a delayed timer callback. Don't add that latency to every step.
        if (t->early && t->blend.end.running && now>t->blend.end.deadline) {
            uint64_t late=now-t->blend.end.deadline;
            played=late>=WD_DAY-played ? WD_DAY : played+(unsigned)late;
        }
    }
    wd_deck_accept(d,t->video,t->media_ms,now,local_ms,played);
    t->active=false;
}

int wd_transition_skip(WdTransition *t,WdDeck *d,uint64_t now)
{
    if (!t->active) return WD_STAY;
    int target;
    do target=wd_deck_skip(d); while (target>=0 && target==wd_current(&t->origin));
    if (target>=0) {
        t->primed=false;
        if (t->blend.started) {
            t->early=false;
            return quick(t,target,now,t->blend.span);
        }
        return target;
    }
    // Never retry the same broken entry in a zero-delay loop. Preserve the
    // last working scene. A manual selection can try the playlist again.
    wd_transition_cancel(t,d);
    d->finished=true;
    return WD_STAY;
}

bool wd_transition_follow(WdTransition *t,WdDeck *d,const uint64_t *media,
                          uint64_t position_ms,uint64_t elapsed_ms,unsigned fade_ms,
                          unsigned local_ms,WdMoment *result)
{
    if (!d || !t || !media || !result || !d->count || d->count>WD_STEPS ||
        (!d->prepared && !t->active) || !elapsed_ms || local_ms>=WD_DAY) return false;
    const WdSequence *cursor=t->active ? &t->origin : &d->sequence;
    const WdTimer *clock=t->active ? &t->blend.end : &d->timer;
    if (clock->running || cursor->count!=d->count) return false;
    int current=wd_current(cursor);
    if (current<0 || (unsigned)current>=d->count) return false;
    WdMoment m={.at=*cursor,.duration=d->duration,.incoming=WD_STAY};
    uint64_t left=clock->left;
    if (!d->themed && (t->active ? t->early : !d->finished)) {
        uint64_t late=wd_timer_overrun(clock,cursor,0);
        elapsed_ms=late>UINT64_MAX-elapsed_ms ? UINT64_MAX : elapsed_ms+late;
    }
    if (t->active && !t->early) {
        // A navigation request takes precedence over the old countdown.
        // Before the new scene is ready the existing request remains pending.
        if (!t->primed || !t->blend.started) return false;
        cursor=&d->sequence;
        current=wd_current(cursor);
        if (current<0 || (unsigned)current>=d->count) return false;
        m.at=*cursor;
        m.duration=wd_deck_duration(d,t->video,t->media_ms);
        position_ms=t->blend.span>left ? t->blend.span-left : 0;
        left=position_ms<m.duration ? m.duration-position_ms : 0;
    }
    if (d->themed || (!t->active && d->finished)) {
        m.ended=d->finished;
        int target=d->dark && d->count>1 ? 1 : 0;
        if (d->themed && target!=d->scheduled) {
            if (!wd_sequence(&m.at,d->count,WD_LOOP,0,target)) return false;
            current=target;
            position_ms=elapsed_ms=0;
        }
        m.position_ms=wd_media_after(position_ms,elapsed_ms,media[current]);
    } else if (!wd_follow(&m,d->steps,media,cursor,position_ms,left,elapsed_ms,fade_ms,local_ms)) {
        return false;
    }
    WdSequence next=m.at;
    if (m.incoming>=0) {
        if (next.mode==WD_DAILY) {
            if (!wd_sequence(&next,d->count,WD_DAILY,0,m.incoming)) return false;
        } else if (!wd_advance(&next,1) || wd_current(&next)!=m.incoming) return false;
    }
    *t=(WdTransition){};
    d->sequence=m.at;
    d->direction=1;
    d->attempts=0;
    d->prepared=true;
    d->finished=m.ended;
    d->duration=m.duration;
    d->playhead=(WdPlayhead){.position_ms=m.position_ms};
    if (d->themed) d->scheduled=d->dark && d->count>1 ? 1 : 0;
    if (m.at.mode==WD_DAILY) d->scheduled=wd_current(&m.at);
    wd_timer_set(&d->timer,m.left);
    if (m.incoming>=0) {
        remember(t,d);
        t->active=t->early=t->blend.started=true;
        t->blend.span=m.span;
        wd_timer_set(&t->blend.end,m.left);
        d->sequence=next;
        if (next.mode==WD_DAILY) d->scheduled=m.incoming;
        prepare(d);
    }
    *result=m;
    return true;
}

void wd_resume_hold(WdResume *r,uint64_t now,bool count)
{
    wd_hidden_clock(&r->clock,now,count);
    r->pass=0;
}

bool wd_resume_step(WdResume *r,WdTransition *t,WdDeck *d,const uint64_t *media,
                    uint64_t now,unsigned fade_ms,unsigned local_ms,WdMoment *result)
{
    wd_hidden_clock(&r->clock,now,false);
    uint64_t elapsed=r->clock.elapsed;
    unsigned pass=r->pass;
    *r=(WdResume){};
    if (!elapsed || !d || !t || d->playhead.running) return false;
    bool primed=pass && t->active && t->primed;
    int incoming=primed ? wd_current(&d->sequence) : WD_STAY;
    bool video=primed && t->video;
    uint64_t length=primed ? t->media_ms : 0;
    if (!wd_transition_follow(t,d,media,wd_deck_position(d,now),elapsed,fade_ms,local_ms,result))
        return false;
    if (primed && t->active && incoming==result->incoming) {
        // The same second decoder is ready even though its mix has advanced.
        t->primed=true;
        t->media_ms=length;
        t->video=video;
    }
    // A very slow machine and very short clips must still make progress.
    // Allow one correction and two changes of scene before presenting.
    if (pass<3) {
        r->pass=pass+1;
        wd_hidden_clock(&r->clock,now,true);
    }
    return true;
}
