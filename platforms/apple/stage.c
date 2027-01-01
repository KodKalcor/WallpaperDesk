#include "stage.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    Stage *stage;
    StageLayer *layer;
    uint64_t generation,duration;
    unsigned size,index;
    Obj image;
    char file[];
} Job;

static void evaluate(Stage *s);
static void next_duration(Stage *s);
static void recover(Stage *s,const WdMoment *at,uint64_t now,bool initial);

static void schedule(Stage *s,int ms)
{
    dispatch_time_t when=ms<0 ? DISPATCH_TIME_FOREVER :
        dispatch_time(DISPATCH_TIME_NOW,(int64_t)ms*NSEC_PER_MSEC);
    dispatch_source_set_timer(s->timer,when,DISPATCH_TIME_FOREVER,2*NSEC_PER_MSEC);
}

static void wake(void *context)
{
    Obj pool=NEW("NSAutoreleasePool");
    evaluate(context);
    wd_drop(pool);
}

void stage_open(Stage *s,Obj root,void (*report)(Stage *,int))
{
    if (!s->timer) {
        s->timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
        dispatch_set_context(s->timer,s);
        dispatch_source_set_event_handler_f(s->timer,wake);
        schedule(s,-1);
        dispatch_resume(s->timer);
    }
    s->front=&s->slots[0];
    s->back=&s->slots[1];
    s->front->index=s->back->index=-1;
    s->root=root;
    s->report=report;
    s->active=true;
    s->manual=s->pinned=false;
    s->scale=1;
    FLAG(root,"setMasksToBounds:",true);
}

static void begin(void)
{
    ACTION(CLS("CATransaction"),"begin");
    FLAG(CLS("CATransaction"),"setDisableActions:",true);
}

static void commit(void) { ACTION(CLS("CATransaction"),"commit"); }

static uint64_t millis(MediaTime t)
{
    return (t.flags&1u) && !(t.flags&28u) && t.scale>0 && t.value>0 &&
           t.value<=(int64_t)t.scale*86400 ? (uint64_t)t.value*1000u/(unsigned)t.scale : 0;
}

static MediaTime time_at(uint64_t ms)
{
    return (MediaTime){(int64_t)ms,1000,1,0};
}

static uint64_t position(StageLayer *l)
{
    return millis(l->ready && l->player ? wd_time_of(l->player,"currentTime") : l->resume);
}

static void play(StageLayer *l,bool playing)
{
    if (!l->player || l->playing==playing) return;
    ACTION(l->player,playing ? "play" : "pause");
    l->playing=playing;
}

static void dispose(StageLayer *l)
{
    if (!l) return;
    play(l,false);
    if (l->player) {
        FLAG(l->player,"setMuted:",true);
        PUT(l->layer,"setPlayer:",nullptr);
        PUT(l->player,"replaceCurrentItemWithPlayerItem:",nullptr);
    }
    if (l->surface) ACTION(l->surface,"removeFromSuperlayer");
    wd_drop(l->player);
    wd_drop(l->item);
    wd_drop(l->surface);
    wd_drop(l->layer);
    *l=(StageLayer){.index=-1,.generation=l->generation+1,.loading_image=l->loading_image};
}

void stage_clear(Stage *s)
{
    if (s->timer) schedule(s,-1);
    dispose(s->front);
    dispose(s->back);
    wd_plan_release(&s->options.plan);
    s->generation++;
    s->release_at=s->weight=s->metadata=0;
    s->accepted=s->rebuilding=false;
    s->pinned=s->manual;
    s->recovery=(WdResume){};
    s->transition=(WdTransition){};
    memset(s->media,0,sizeof(s->media));
}

// The opaque surface includes letterboxing. Fading the surface rather than
// the cropped content prevents the previous scene from showing in the bars.
static void place(Stage *s,StageLayer *l)
{
    if (!l || !l->surface || l->index<0 || s->width<=0 || s->height<=0) return;
    Box area=box(0,0,s->width,s->height);
    A1(void,l->surface,"setFrame:",Box,area);
    if (l->px && l->py) {
        double scale=s->scale;
        int w=(int)(s->width*scale+0.5),h=(int)(s->height*scale+0.5);
        WdFit fit=s->options.plan.deck.steps[l->index].fit;
        WdBlit r=wd_fit((int)l->px,(int)l->py,w,h,fit);
        if (r.source.w>0 && r.source.h>0) {
            double sx=r.target.w/(r.source.w*scale),sy=r.target.h/(r.source.h*scale);
            area=box(r.target.x/scale-r.source.x*sx,r.target.y/scale-r.source.y*sy,l->px*sx,l->py*sy);
        }
    }
    A1(void,l->layer,"setFrame:",Box,area);
}

void stage_size(Stage *s,double width,double height,double scale)
{
    s->width=width;
    s->height=height;
    s->scale=scale>0 ? scale : 1;
    begin();
    place(s,s->front);
    place(s,s->back);
    commit();
}

static bool surface(Stage *s,StageLayer *l)
{
    l->surface=wd_keep(GET(CLS("CALayer"),"layer"));
    if (!l->surface || !l->layer) return false;
    begin();
#ifdef WD_IOS
    Obj color=GET(CLS("UIColor"),"blackColor");
#else
    Obj color=GET(CLS("NSColor"),"blackColor");
#endif
    PUT(l->surface,"setBackgroundColor:",GET(color,"CGColor"));
    FLAG(l->surface,"setMasksToBounds:",true);
    A1(void,l->surface,"setOpacity:",float,0.f);
    place(s,l);
    PUT(l->surface,"addSublayer:",l->layer);
    if (l==s->front && s->back->surface)
        A2(void,s->root,"insertSublayer:below:",Obj,l->surface,Obj,s->back->surface);
    else PUT(s->root,"addSublayer:",l->surface);
    commit();
    return true;
}

static void sound(Stage *s,StageLayer *l,unsigned amount)
{
    if (!l || !l->player) return;
    bool audible=l->ready && s->active && !s->rebuilding && s->options.volume && amount;
    float gain=(float)s->options.volume*(float)amount/(100.f*WD_UNITY);
    A1(void,l->player,"setVolume:",float,audible ? gain : 0.f);
    FLAG(l->player,"setMuted:",!audible);
}

void stage_volume(Stage *s,int volume)
{
    if (volume<0 || volume>100) return;
    s->options.volume=volume;
    sound(s,s->front,WD_UNITY-s->weight);
    sound(s,s->back,s->weight);
}

static void composite(Stage *s,unsigned weight,bool moving)
{
    StageLayer *a=s->front,*b=s->back;
    s->weight=weight;
    begin();
    if (a->ready) A1(void,a->surface,"setOpacity:",float,1.f);
    if (b->ready) A1(void,b->surface,"setOpacity:",float,(float)weight/WD_UNITY);
    commit();
    stage_volume(s,s->options.volume);
    if (a->ready) play(a,s->active);
    if (b->ready) play(b,s->active && moving);
}

static void assign(Stage *s,StageLayer *l,int index,uint64_t seek)
{
    dispose(l);
    l->index=index;
    if (index<0) return;
    l->movie=s->options.video[index];
    l->resume=time_at(seek);
}

static void failed(Stage *s,StageLayer *l)
{
    WdDeck *d=&s->options.plan.deck;
    s->rebuilding=false;
    s->recovery=(WdResume){};
    if (l==s->back) {
        int target=wd_transition_skip(&s->transition,d,wd_now_ms());
        assign(s,l,target,0);
        composite(s,0,false);
        schedule(s,10);
        return;
    }
    wd_transition_cancel(&s->transition,d);
    dispose(s->back);
    s->weight=0;
    s->accepted=false;
    int index=wd_deck_skip(d);
    assign(s,l,index,0);
    // One callback per attempt, even for an entire list of bad files.
    schedule(s,index>=0 ? 10 : -1);
    if (index<0 && s->report) s->report(s,-1);
}

Obj stage_image(const char *path,unsigned size)
{
    Obj url=wd_file_url(path);
    Obj source=url ? oc.image_source(url,nullptr) : nullptr;
    if (!source) return nullptr;
    Obj opts=GET(CLS("NSMutableDictionary"),"dictionary");
    Obj yes=A1(Obj,CLS("NSNumber"),"numberWithBool:",bool,true);
    Obj limit=A1(Obj,CLS("NSNumber"),"numberWithUnsignedInt:",unsigned,size);
    A2(void,opts,"setObject:forKey:",Obj,yes,Obj,oc.always);
    A2(void,opts,"setObject:forKey:",Obj,yes,Obj,oc.transform);
    A2(void,opts,"setObject:forKey:",Obj,yes,Obj,oc.cache);
    A2(void,opts,"setObject:forKey:",Obj,limit,Obj,oc.thumbnail_size);
    Obj image=oc.thumbnail(source,0,opts);
    oc.release_cf(source);
    return image;
}

static Job *new_job(Stage *s,StageLayer *l,unsigned index)
{
    const char *path=s->options.plan.paths[index];
    if (!path) return nullptr;
    size_t n=strlen(path)+1;
    Job *job=malloc(sizeof(*job)+n);
    if (!job) return nullptr;
    *job=(Job){.stage=s,.layer=l,.generation=l ? l->generation : s->generation,.index=index};
    memcpy(job->file,path,n);
    return job;
}

static void duration_done(void *context)
{
    Job *job=context;
    Stage *s=job->stage;
    if (job->generation==s->generation && !s->media[job->index]) s->media[job->index]=job->duration;
    s->probing=false;
    free(job);
    next_duration(s);
}

static void duration_work(void *context)
{
    Job *job=context;
    Obj pool=NEW("NSAutoreleasePool");
    Obj asset=wd_media_asset(job->file);
    if (asset) job->duration=millis(wd_duration(asset));
    wd_drop(pool);
    dispatch_async_f(dispatch_get_main_queue(),job,duration_done);
}

// Read the duration of future items once, off the UI queue. A long jump
// across unknown automatic steps should not cost one decoder per clip.
static void next_duration(Stage *s)
{
    if (s->probing || !s->active || !s->accepted || !s->options.sync_hidden) return;
    while (s->metadata<s->options.plan.deck.count) {
        unsigned i=s->metadata++;
        if (!s->options.video[i] || s->media[i]) continue;
        Job *job=new_job(s,nullptr,i);
        if (!job) continue;
        s->probing=true;
        dispatch_async_f(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT,0),job,duration_work);
        return;
    }
}

static void image_done(void *context)
{
    Job *job=context;
    Stage *s=job->stage;
    StageLayer *l=job->layer;
    Obj pool=NEW("NSAutoreleasePool");
    l->loading_image=false;
    bool current=job->generation==l->generation;
    if (current && job->image) {
        l->px=(unsigned)oc.image_width(job->image);
        l->py=(unsigned)oc.image_height(job->image);
        l->layer=wd_keep(GET(CLS("CALayer"),"layer"));
        PUT(l->layer,"setContents:",job->image);
        l->ready=surface(s,l);
    }
    if (job->image) oc.release_cf(job->image);
    free(job);
    if (current && !l->ready) failed(s,l);
    else if (s->active || s->manual) evaluate(s);
    wd_drop(pool);
}

static void image_work(void *context)
{
    Job *job=context;
    Obj pool=NEW("NSAutoreleasePool");
    job->image=stage_image(job->file,job->size);
    wd_drop(pool);
    dispatch_async_f(dispatch_get_main_queue(),job,image_done);
}

static bool start_image(Stage *s,StageLayer *l)
{
    if (l->loading_image) return true;
    Job *job=new_job(s,l,(unsigned)l->index);
    if (!job) return false;
    unsigned pixels=(unsigned)((s->width>s->height ? s->width : s->height)*s->scale+0.5);
    WdFit fit=s->options.plan.deck.steps[l->index].fit;
    if (fit==WD_CENTER) pixels=8192;
    if (fit==WD_COVER) pixels=pixels*3/2;
    if (pixels<512) pixels=512;
    if (pixels>8192) pixels=8192;
    job->size=pixels;
    l->loading_image=true;
    dispatch_async_f(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT,0),job,image_work);
    return true;
}

static bool start_movie(Stage *s,StageLayer *l,uint64_t now)
{
    Obj asset=wd_media_asset(s->options.plan.paths[l->index]);
    if (!asset) return false;
    l->item=wd_keep(A1(Obj,CLS("AVPlayerItem"),"playerItemWithAsset:",Obj,asset));
    if (!l->item) return false;
    l->player=wd_keep(A1(Obj,CLS("AVPlayer"),"playerWithPlayerItem:",Obj,l->item));
    if (!l->player) return false;
    FLAG(l->player,"setMuted:",true);
    FLAG(l->player,"setAutomaticallyWaitsToMinimizeStalling:",false);
    l->layer=wd_keep(A1(Obj,CLS("AVPlayerLayer"),"playerLayerWithPlayer:",Obj,l->player));
    if (!l->layer) return false;
    PUT(l->layer,"setVideoGravity:",oc.resize);
    if (!surface(s,l)) return false;
    l->deadline=now+15000;
    // A prepared incoming player is not advanced during the preroll.
    if (l==s->front && !millis(l->resume) && !s->rebuilding && !s->manual) play(l,true);
    return true;
}

static int poll_movie(Stage *s,StageLayer *l,uint64_t now)
{
    if (!l->player) return start_movie(s,l,now) ? 16 : -1;
    long state=A0(long,l->item,"status");
    if (state==2 || A0(long,l->player,"status")==2 || now>=l->deadline) return -1;
    if (state!=1) return 35;
    if (millis(l->resume) || l->seek_until || s->recovery.pass) {
        if (!l->seek_until) {
            if (s->recovery.pass) {
                uint64_t length=s->media[l->index];
                if (!length) length=millis(wd_duration(l->item));
                uint64_t since=s->recovery.clock.since;
                if (length) l->resume=time_at(wd_media_after(millis(l->resume),now>since ? now-since : 0,length));
            }
            MediaTime zero=time_at(0);
            A3(void,l->player,"seekToTime:toleranceBefore:toleranceAfter:",
               MediaTime,l->resume,MediaTime,zero,MediaTime,zero);
            l->seek_until=now+2000;
            return 16;
        }
        if (now<l->seek_until) {
            uint64_t current=millis(wd_time_of(l->player,"currentTime")),wanted=millis(l->resume);
            if (current+50<wanted || current>wanted+50) return 18;
        }
    }
    if (!A0(bool,l->layer,"isReadyForDisplay")) return now+14500>=l->deadline ? 120 : 18;
    Extent size=A0(Extent,l->item,"presentationSize");
    if (size.w>0 && size.h>0 && size.w<=65536 && size.h<=65536) {
        l->px=(unsigned)(size.w+0.5);
        l->py=(unsigned)(size.h+0.5);
    }
    begin();
    place(s,l);
    commit();
    uint64_t duration=millis(wd_duration(l->item));
    if (duration) s->media[l->index]=duration;
    l->resume=(MediaTime){};
    l->seek_until=0;
    l->ready=true;
    return 0;
}

static void sooner(int *wait,int ms)
{
    if (ms>=0 && (*wait<0 || ms<*wait)) *wait=ms;
}

static bool prepare(Stage *s,StageLayer *l,uint64_t now,int *wait)
{
    if (l->ready) return true;
    if (l->index<0 || !s->options.plan.paths[l->index]) { failed(s,l); return false; }
    if (!l->movie) {
        if (!start_image(s,l)) { failed(s,l); return false; }
    } else {
        int delay=poll_movie(s,l,now);
        if (delay<0) { failed(s,l); return false; }
        if (delay) sooner(wait,delay);
    }
    return true;
}

static void promote(Stage *s,uint64_t now)
{
    wd_transition_commit(&s->transition,&s->options.plan.deck,now,wd_local_ms());
    StageLayer *old=s->front;
    s->front=s->back;
    s->back=old;
    begin();
    A1(void,s->front->surface,"setOpacity:",float,1.f);
    dispose(old);
    commit();
    s->rebuilding=false;
    composite(s,0,false);
    if (s->report) s->report(s,s->front->index);
}

static void evaluate(Stage *s)
{
    StageLayer *a=s->front,*b=s->back;
    if (!a || a->index<0) return;
    uint64_t now=wd_now_ms();
    if (!s->active && !s->manual) {
        if (!s->release_at) return;
        if (now<s->release_at) schedule(s,(int)(s->release_at-now));
        else stage_background(s);
        return;
    }
    WdDeck *d=&s->options.plan.deck;
    WdTransition *t=&s->transition;
    int wait=WD_STAY;
    unsigned fade=(unsigned)s->options.fade_ms;
    if (!prepare(s,a,now,&wait)) return;
    // Both layers can load and seek at the same time. Neither gets audio
    // until the pair has been checked against the presentation clock.
    bool pair=s->rebuilding && t->active;
    if (pair && !prepare(s,b,now,&wait)) return;
    if (!a->ready || (pair && !b->ready)) { schedule(s,wait); return; }
    bool notify=!s->accepted || s->rebuilding;
    if (s->rebuilding && s->active && s->recovery.pass) {
        WdMoment at;
        now=wd_now_ms();
        if (wd_resume_step(&s->recovery,t,d,s->media,now,fade,wd_local_ms(),&at)) {
            recover(s,&at,now,false);
            a=s->front;
            b=s->back;
            if (!a->ready || (t->active && !b->ready)) { schedule(s,0); return; }
        }
    }
    s->recovery=(WdResume){};
    s->rebuilding=false;
    if (!s->accepted) {
        wd_deck_ready(d,a->movie,s->media[a->index],now,wd_local_ms());
        s->accepted=true;
    }
    int target=wd_transition_tick(t,d,now,wd_local_ms(),s->active,fade);
    if (target>=0) assign(s,b,target,0);
    if (t->active) {
        if (!prepare(s,b,now,&wait)) return;
        if (b->ready) wd_transition_ready(t,d,now,b->movie,s->media[b->index],!a->movie);
    }
    int weight=wd_transition_weight(t,now);
    bool blending=weight>=0 && b->ready;
    if (blending && weight>=WD_UNITY) {
        promote(s,now);
        notify=false;
    } else {
        composite(s,blending ? (unsigned)weight : 0,blending);
        if (blending && s->active) sooner(&wait,16);
    }
    if (notify && s->report) s->report(s,s->front->index);
    next_duration(s);
    if (s->active) sooner(&wait,wd_transition_delay(t,d,now,fade));
    schedule(s,wait);
}

bool stage_apply(Stage *s,WdOptions *source)
{
    int index=wd_deck_start(&source->plan.deck,wd_plan_preset(&source->plan),wd_seed(),-1,wd_local_ms());
    if (index<0 || !s->front) return false;
    stage_clear(s);
    s->options=*source;
    wd_options_init(source);
    assign(s,s->front,index,0);
    evaluate(s);
    return true;
}

// Keep the two requested positions even when UIKit suspends the process.
// No timer, AVPlayer or decoded surface is needed in the background.
void stage_background(Stage *s)
{
    if (!s->front || s->active || s->manual || s->front->index<0) return;
    schedule(s,-1);
    s->release_at=0;
    s->rebuilding=s->accepted;
    for (unsigned i=0;i<2;i++) {
        StageLayer *l=&s->slots[i];
        if (l->index>=0) assign(s,l,l->index,position(l));
    }
}

static void arm_release(Stage *s)
{
    int delay=s->options.unload_seconds*1000;
    bool movie=s->front->player || s->back->player;
    s->release_at=!s->active && !s->manual && movie && delay ? wd_now_ms()+delay : 0;
    schedule(s,s->release_at ? delay : -1);
}

void stage_unload_after(Stage *s,int seconds)
{
    if (seconds<0 || seconds>WD_UNLOAD_MAX || seconds==s->options.unload_seconds) return;
    s->options.unload_seconds=seconds;
    if (s->timer && s->front && !s->active && !s->manual) arm_release(s);
}

void stage_timing(Stage *s,int fade_ms,bool sync_hidden)
{
    if (fade_ms<0 || fade_ms>WD_FADE_MAX) return;
    if (s->options.sync_hidden!=sync_hidden) {
        s->recovery=(WdResume){};
        s->options.sync_hidden=sync_hidden;
        if (sync_hidden && !s->active && !s->pinned && s->accepted)
            wd_resume_hold(&s->recovery,wd_now_ms(),true);
    }
    // Let a visible blend finish at its original speed. A silent preroll
    // can be rescheduled without changing the displayed frame.
    if (s->options.fade_ms!=fade_ms && s->transition.active && s->transition.early &&
        !s->transition.blend.started) {
        wd_transition_cancel(&s->transition,&s->options.plan.deck);
        dispose(s->back);
    }
    s->options.fade_ms=fade_ms;
    if (s->active && s->accepted) evaluate(s);
}

static void restore(Stage *s,StageLayer *l,int target,uint64_t seek,uint64_t now,bool initial)
{
    if (target<0 || target!=l->index || (!l->ready && !l->player)) {
        assign(s,l,target,seek);
        return;
    }
    if (!l->player) return;
    if (!initial && l->ready) {
        if (!s->recovery.pass || l->corrected) return;
        uint64_t pos=position(l),duration=s->media[target];
        uint64_t delta=pos>seek ? pos-seek : seek-pos;
        if (duration) {
            delta%=duration;
            if (duration-delta<delta) delta=duration-delta;
        }
        if (delta<=65) return;
    }
    l->corrected=!initial;
    play(l,false);
    FLAG(l->player,"setMuted:",true);
    l->ready=false;
    l->resume=time_at(seek);
    l->deadline=now+15000;
    l->seek_until=0;
    // A loop may put the cursor precisely at zero. That requires an actual
    // seek when reusing an existing player as well.
    if (!seek && !s->recovery.pass) {
        MediaTime zero=time_at(0);
        A3(void,l->player,"seekToTime:toleranceBefore:toleranceAfter:",
           MediaTime,zero,MediaTime,zero,MediaTime,zero);
        l->seek_until=now+2000;
    }
}

static void recover(Stage *s,const WdMoment *at,uint64_t now,bool initial)
{
    int index=wd_current(&at->at);
    if (s->back->index==index && s->front->index!=index) {
        StageLayer *old=s->front;
        s->front=s->back;
        s->back=old;
        // The previous lower surface must not cover the new front.
        dispose(old);
    }
    restore(s,s->front,index,at->position_ms,now,initial);
    restore(s,s->back,at->incoming,wd_incoming_position(at,s->media),now,initial);
}

void stage_activity(Stage *s,bool active,bool manual)
{
    manual=manual && !active;
    if (active==s->active && manual==s->manual) return;
    s->active=active;
    s->manual=manual;
    s->release_at=0;
    if (!s->front || s->front->index<0) return;
    if (manual) s->pinned=true;
    uint64_t now=wd_now_ms();
    if (!active) {
        wd_resume_hold(&s->recovery,now,s->options.sync_hidden && !s->pinned && s->accepted);
        wd_transition_tick(&s->transition,&s->options.plan.deck,now,wd_local_ms(),false,(unsigned)s->options.fade_ms);
        stage_volume(s,s->options.volume);
        play(s->front,false);
        play(s->back,false);
        if (!manual) { arm_release(s); return; }
    }
    for (int i=0;i<2;i++) {
        StageLayer *l=&s->slots[i];
        if (!l->ready && l->player) { l->deadline=now+15000; l->seek_until=0; }
    }
    WdMoment at;
    if (wd_resume_step(&s->recovery,&s->transition,&s->options.plan.deck,s->media,now,
                       (unsigned)s->options.fade_ms,wd_local_ms(),&at)) {
        s->rebuilding=true;
        if (manual) s->recovery=(WdResume){};
        recover(s,&at,now,true);
    } else if (s->options.plan.mode==WD_DAILY && active && s->transition.early && s->transition.active) {
        wd_transition_cancel(&s->transition,&s->options.plan.deck);
        dispose(s->back);
    }
    if (active) s->pinned=false;
    evaluate(s);
}

void stage_appearance(Stage *s,bool dark)
{
    WdPlan *p=&s->options.plan;
    if (p->trigger!=WD_ON_THEME || p->deck.dark==dark) return;
    p->deck.dark=dark;
    if (s->active && s->accepted) evaluate(s);
}

void stage_clock(Stage *s)
{
    if (s->active && s->accepted && s->options.plan.mode==WD_DAILY) {
        wd_transition_cancel(&s->transition,&s->options.plan.deck);
        dispose(s->back);
        evaluate(s);
    }
}

void stage_move(Stage *s,int direction)
{
    if (!s->active || !s->accepted || s->rebuilding || s->options.plan.deck.count<2) return;
    WdDeck *d=&s->options.plan.deck;
    uint64_t now=wd_now_ms();
    if (s->transition.active) {
        if (s->transition.primed && s->transition.blend.started && s->back->ready) {
            promote(s,now);
            if (direction>0) { evaluate(s); return; }
        } else {
            wd_transition_cancel(&s->transition,d);
            dispose(s->back);
        }
    }
    int target=wd_transition_move(&s->transition,d,now,direction,(unsigned)s->options.fade_ms);
    if (target>=0) assign(s,s->back,target,0);
    evaluate(s);
}

void stage_end(Stage *s,Obj item,bool error)
{
    if (!item || !s->front) return;
    StageLayer *l=s->front->item==item ? s->front : s->back->item==item ? s->back : nullptr;
    if (!l) return;
    if (error || (!l->ready && !l->seek_until)) { failed(s,l); return; }
    if (s->active) evaluate(s);
    if (l->item!=item) return;
    bool loop=l->playing;
    l->playing=false;
    A1(void,l->player,"seekToTime:",MediaTime,time_at(0));
    if (loop && s->active) play(l,true);
}
