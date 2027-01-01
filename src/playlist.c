#include "playlist.h"

// This only selects slides. Keep the permutation reproducible across platforms.
static uint32_t draw(uint32_t *state)
{
    *state=*state*1664525u+1013904223u;
    return *state;
}

static void shuffle(WdSequence *s)
{
    uint32_t state=s->seed;
    for (unsigned i=0;i<s->count;i++) s->order[i]=(uint16_t)i;
    if (s->mode!=WD_SHUFFLE) return;
    unsigned first=state%s->count;
    s->order[first]=0;
    s->order[0]=(uint16_t)first;
    for (unsigned i=s->count;i>2;i--) {
        unsigned j=1+(unsigned)(((uint64_t)draw(&state)*(i-1))>>32);
        uint16_t tmp=s->order[i-1];
        s->order[i-1]=s->order[j];
        s->order[j]=tmp;
    }
}

bool wd_sequence(WdSequence *s,unsigned count,WdOrder mode,uint32_t seed,int start)
{
    if (!s || !count || count>WD_STEPS || (unsigned)mode>=WD_ORDER_COUNT ||
        start < -1 || start>=(int)count) return false;
    s->mode=mode;
    s->count=count;
    s->cursor=0;
    s->seed=seed;
    shuffle(s);
    if (start>=0) while (s->order[s->cursor]!=start) s->cursor++;
    return true;
}

int wd_current(const WdSequence *s)
{
    if (!s || !s->count || s->count>WD_STEPS || s->cursor>=s->count) return -1;
    return s->order[s->cursor];
}

bool wd_advance(WdSequence *s,int direction)
{
    if (wd_current(s)<0 || (direction!=1 && direction!=-1)) return false;
    if (direction<0) {
        if (s->cursor) s->cursor--;
        else if (s->mode!=WD_ONCE) s->cursor=s->count-1;
        else return false;
    } else if (s->cursor+1<s->count) s->cursor++;
    else {
        if (s->mode==WD_ONCE) return false;
        int previous=wd_current(s);
        s->cursor=0;
        if (s->mode==WD_SHUFFLE && s->count>1) {
            draw(&s->seed);
            if (s->seed%s->count==(unsigned)previous) {
                if (s->seed==UINT32_MAX) s->seed--;
                else s->seed++;
            }
            shuffle(s);
        }
    }
    return true;
}

uint64_t wd_step_ms(unsigned seconds,bool video,uint64_t media_ms)
{
    if (seconds>86400) return 0;
    if (seconds) return (uint64_t)seconds*1000;
    if (video && media_ms>0 && media_ms<=WD_DAY) return media_ms;
    return WD_DEFAULT_SECONDS*1000u;
}

bool wd_steps_valid(const WdStep *steps,unsigned count,WdOrder mode)
{
    if (!steps || !count || count>WD_STEPS || (unsigned)mode>=WD_ORDER_COUNT) return false;
    uint32_t used[45]={};
    for (unsigned i=0;i<count;i++) {
        const WdStep *step=steps+i;
        unsigned minute=step->minute;
        if (step->asset<=0 || step->seconds>86400 || minute>=1440 || (unsigned)step->fit>=WD_FIT_COUNT)
            return false;
        if (mode==WD_DAILY) {
            uint32_t bit=1u<<(minute%32);
            if (used[minute/32]&bit) return false;
            used[minute/32]|=bit;
        }
    }
    return true;
}

int wd_schedule(const WdStep *steps,unsigned count,unsigned local_ms,unsigned *until)
{
    if (!steps || !count || count>WD_STEPS || local_ms>=WD_DAY || !until) return -1;
    unsigned age=WD_DAY,wait=WD_DAY;
    int index=-1;
    for (unsigned i=0;i<count;i++) {
        if (steps[i].minute>=1440) return -1;
        unsigned when=steps[i].minute*60000u;
        unsigned elapsed=(local_ms+WD_DAY-when)%WD_DAY;
        if (elapsed<age) {
            age=elapsed;
            index=(int)i;
        }
        if (WD_DAY-elapsed<wait) wait=WD_DAY-elapsed;
    }
    *until=wait;
    return index;
}

void wd_timer_set(WdTimer *t,uint64_t delay)
{
    *t=(WdTimer){.left=delay};
}

uint64_t wd_timer_left(const WdTimer *t,uint64_t now)
{
    if (!t->running) return t->left;
    return t->deadline>now ? t->deadline-now : 0;
}

// A cover notification can arrive before a delayed playlist callback.
// The incoming clip has already been advancing since the old deadline.
// Civil time and a held final frame already account for that interval.
uint64_t wd_timer_overrun(const WdTimer *t,const WdSequence *s,uint64_t now)
{
    if (s->count<=1 || s->mode==WD_DAILY ||
        (s->mode==WD_ONCE && s->cursor+1==s->count)) return 0;
    if (!t->running) return t->late;
    return now>t->deadline ? now-t->deadline : 0;
}

bool wd_timer_due(WdTimer *t,uint64_t now,bool active)
{
    if (!active && t->running) {
        uint64_t late=now>t->deadline ? now-t->deadline : 0;
        wd_timer_set(t,wd_timer_left(t,now));
        t->late=late;
    }
    if (active && !t->running) {
        t->deadline=t->left>UINT64_MAX-now ? UINT64_MAX : now+t->left;
        if (t->late) t->deadline=now>t->late ? now-t->late : 0;
        t->late=0;
        t->running=true;
    }
    return active && now>=t->deadline;
}

unsigned wd_fade_span(unsigned request_ms,uint64_t outgoing_ms,uint64_t incoming_ms)
{
    if (request_ms>WD_FADE_MAX) request_ms=WD_FADE_MAX;
    // Reserve room at both ends of a short clip. Never need a third layer.
    if (request_ms>outgoing_ms/2) request_ms=(unsigned)(outgoing_ms/2);
    if (request_ms>incoming_ms/2) request_ms=(unsigned)(incoming_ms/2);
    return request_ms;
}

unsigned wd_fade_lead(unsigned request_ms,uint64_t outgoing_ms)
{
    unsigned span=wd_fade_span(request_ms,outgoing_ms,WD_DAY);
    return span ? span+WD_PREROLL_MS : 0;
}

unsigned wd_preroll_budget(unsigned previous,uint64_t prepared_ms)
{
    // Cover a slow decoder's next startup with a margin. Decay the extra
    // reservation over subsequent clips, without a background sampler.
    enum { MAXIMUM=2500 };
    if (previous>MAXIMUM) previous=MAXIMUM;
    if (prepared_ms>=MAXIMUM) return MAXIMUM;
    unsigned want=150+(unsigned)prepared_ms*3/2;
    if (want>MAXIMUM) want=MAXIMUM;
    if (want<WD_PREROLL_MS) want=WD_PREROLL_MS;
    if (previous>want) want+=(previous-want)*7/8;
    return want;
}

void wd_blend_plan(WdBlend *mix,unsigned request_ms,uint64_t outgoing_ms,uint64_t left,uint64_t now)
{
    *mix=(WdBlend){.span=wd_fade_span(request_ms,outgoing_ms,WD_DAY)};
    wd_timer_set(&mix->end,left);
    wd_timer_due(&mix->end,now,true);
}

void wd_blend_limit(WdBlend *mix,uint64_t incoming_ms)
{
    if (!mix->started && mix->span>incoming_ms/2) mix->span=(unsigned)(incoming_ms/2);
}

// A slightly late wake-up is already part of the dissolve. Moving its
// origin forward by even one millisecond on every scene slowly shifts the
// entire playlist. Permit at most one frame of our 15 fps profile, and
// always leave at least three quarters of a short blend visible.
static bool near_start(const WdBlend *mix,uint64_t left)
{
    if (!left || left>mix->span) return false;
    uint64_t late=mix->span-left;
    return late<=67 && late<=mix->span/4;
}

// A scene that was ready before its cue may still be held at its first
// frame when the scheduler wakes. Return a seek offset only for a missed
// cue, never for a late decoder or after most of the fade has expired.
unsigned wd_blend_lag(const WdBlend *mix,uint64_t now,uint64_t prepared)
{
    if (!prepared || mix->started || !mix->end.running || mix->end.deadline<mix->span) return 0;
    uint64_t start=mix->end.deadline-mix->span;
    if (prepared>start || now<=start || now>=mix->end.deadline) return 0;
    uint64_t late=now-start;
    return late<=mix->span/4 && !near_start(mix,mix->span-late) ? (unsigned)late : 0;
}

void wd_blend_allow_late(WdBlend *mix,uint64_t now,bool outgoing_photo)
{
    // Relative playlists only. A still can wait for the full dissolve. If
    // a decoder misses almost an entire movie transition, keep a visible
    // ramp instead of squeezing both streams into the last few frames.
    unsigned floor_ms=outgoing_photo || mix->span<1000 ? mix->span : 1000;
    uint64_t left=wd_timer_left(&mix->end,now);
    if (mix->started || left>=floor_ms || near_start(mix,left)) return;
    bool running=mix->end.running;
    wd_timer_set(&mix->end,floor_ms);
    wd_timer_due(&mix->end,now,running);
}

int wd_blend_wait(const WdBlend *mix,uint64_t now)
{
    if (!mix->end.running) return -1;
    uint64_t left=wd_timer_left(&mix->end,now);
    if (!mix->started) left=left>mix->span ? left-mix->span : 0;
    return left>WD_DAY ? WD_DAY : (int)left;
}

bool wd_blend_start(WdBlend *mix,uint64_t now)
{
    if (mix->started || wd_blend_wait(mix,now)!=0) return false;
    uint64_t left=wd_timer_left(&mix->end,now);
    if (near_start(mix,left)) {
        mix->started=true;
        return true;
    }
    // A very slow decoder can miss the intended start. Prefer a brief
    // dissolve to a flash, while staying inside both clips' limits.
    unsigned minimum=mix->span<WD_FADE_MANUAL ? mix->span : WD_FADE_MANUAL;
    mix->span=left<minimum ? minimum : (unsigned)left;
    wd_timer_set(&mix->end,mix->span);
    wd_timer_due(&mix->end,now,true);
    mix->started=true;
    return true;
}

unsigned wd_blend_weight(const WdBlend *mix,uint64_t now)
{
    if (!mix->started) return 0;
    uint64_t left=wd_timer_left(&mix->end,now);
    return wd_weight(left>mix->span ? 0 : mix->span-left,mix->span);
}

void wd_hidden_clock(WdHidden *clock,uint64_t now,bool hidden)
{
    if (clock->running && now>clock->since) {
        uint64_t delta=now-clock->since;
        clock->elapsed=UINT64_MAX-clock->elapsed<delta ? UINT64_MAX : clock->elapsed+delta;
    }
    clock->since=now;
    clock->running=hidden;
}

uint64_t wd_media_after(uint64_t position_ms,uint64_t elapsed_ms,uint64_t media_ms)
{
    if (!media_ms) return 0;
    uint64_t a=position_ms%media_ms,b=elapsed_ms%media_ms;
    return a>=media_ms-b ? a-(media_ms-b) : a+b;
}

static uint64_t clip_length(const WdStep *steps,const uint64_t *media,int index)
{
    return wd_step_ms(steps[index].seconds,media[index]!=0,media[index]);
}

static uint64_t loop_length(const WdStep *steps,const uint64_t *media,const WdSequence *s,unsigned fade)
{
    uint64_t period=0;
    for (unsigned i=0;i<s->count;i++) {
        uint64_t a=clip_length(steps,media,s->order[i]);
        uint64_t b=clip_length(steps,media,s->order[(i+1)%s->count]);
        period+=a-wd_fade_span(fade,a,b);
    }
    return period;
}

bool wd_follow(WdMoment *result,const WdStep *steps,const uint64_t *media,const WdSequence *cursor,
               uint64_t position_ms,uint64_t left_ms,uint64_t elapsed_ms,
               unsigned fade_ms,unsigned local_ms)
{
    if (!result || !steps || !media || wd_current(cursor)<0 ||
        (unsigned)cursor->mode>=WD_ORDER_COUNT || local_ms>=WD_DAY) return false;
    for (unsigned i=0;i<cursor->count;i++)
        if (cursor->order[i]>=cursor->count || steps[i].seconds>86400) return false;
    WdMoment m={.at=*cursor,.incoming=-1,.left=left_ms};
    int i=wd_current(cursor);
    uint64_t position=position_ms,elapsed=elapsed_ms;
    m.duration=clip_length(steps,media,i);
    if (cursor->count==1) {
        m.ended=true;
        m.left=0;
    } else if (cursor->mode==WD_DAILY) {
        unsigned until;
        i=wd_schedule(steps,cursor->count,local_ms,&until);
        if (i<0 || !wd_sequence(&m.at,cursor->count,WD_DAILY,0,i)) return false;
        m.duration=WD_DAY;
        m.left=until;
        m.span=wd_fade_span(fade_ms,WD_DAY,WD_DAY);
        if (i!=wd_current(cursor) || elapsed_ms>=left_ms) {
            // The new item started before its civil-time boundary.
            position=m.span;
            elapsed=(local_ms+WD_DAY-steps[i].minute*60000u)%WD_DAY;
        }
        if (until<m.span) {
            unsigned ignored;
            m.incoming=wd_schedule(steps,cursor->count,(local_ms+until)%WD_DAY,&ignored);
            if (m.incoming<0) return false;
            m.intro_ms=m.span-until;
        }
    } else {
        bool reduced=false;
        unsigned advances=0;
        while (elapsed>=m.left) {
            if (!wd_advance(&m.at,1)) { // Once holds its final scene.
                m.ended=true;
                m.left=0;
                break;
            }
            elapsed-=m.left;
            i=wd_current(&m.at);
            uint64_t next=clip_length(steps,media,i);
            position=wd_fade_span(fade_ms,m.duration,next);
            m.duration=next;
            m.left=next-position;
            if (!reduced && m.at.mode==WD_LOOP && elapsed>=m.left) {
                // A long absence costs at most one pass over a fixed loop.
                uint64_t period=loop_length(steps,media,&m.at,fade_ms);
                if (!period) return false;
                elapsed%=period;
                reduced=true;
            }
            // Shuffle permutations are stateful. Reject implausibly large
            // discontinuities from a broken clock instead of spinning.
            if (++advances>4194304u) return false;
        }
        if (!m.ended) {
            m.left-=elapsed;
            WdSequence next=m.at;
            if (wd_advance(&next,1)) {
                int j=wd_current(&next);
                m.span=wd_fade_span(fade_ms,m.duration,clip_length(steps,media,j));
                if (m.left<m.span) {
                    m.incoming=j;
                    m.intro_ms=m.span-(unsigned)m.left;
                }
            }
        }
    }
    m.position_ms=wd_media_after(position,elapsed,media[i]);
    *result=m;
    return true;
}
