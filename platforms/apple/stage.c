#include "stage.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    Stage *stage;
    uint64_t generation;
    unsigned size;
    Obj result;
    char file[];
} ImageJob;

static void evaluate(Stage *s);
static void prepare(Stage *s,int index);
static void start_image(Stage *s);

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
    s->root=root;
    s->index=-1;
    s->report=report;
    s->active=true;
    s->manual=false;
    s->scale=1;
    FLAG(root,"setMasksToBounds:",true);
}

static void remove_layer(Obj *layer)
{
    if (*layer) {
        ACTION(*layer,"removeFromSuperlayer");
        wd_drop(*layer);
        *layer=nullptr;
    }
}

static void stop_media(Stage *s)
{
    s->generation++;
    s->release_at=s->seek_until=0;
    s->waiting=s->playing=s->need_image=false;
    if (s->player) {
        ACTION(s->player,"pause");
        if (s->visible_movie) PUT(s->visible,"setPlayer:",nullptr);
        PUT(s->loading,"setPlayer:",nullptr);
        PUT(s->player,"replaceCurrentItemWithPlayerItem:",nullptr);
        wd_drop(s->player);
        wd_drop(s->item);
        s->player=s->item=nullptr;
    }
    remove_layer(&s->loading);
    if (s->visible_movie) remove_layer(&s->visible);
    s->visible_movie=false;
}

void stage_clear(Stage *s)
{
    if (s->timer) schedule(s,-1);
    stop_media(s);
    remove_layer(&s->visible);
    wd_plan_release(&s->options.plan);
    s->index=-1;
    s->resume_time=(MediaTime){};
    s->installed=s->accepted=false;
}

static void begin(void)
{
    ACTION(CLS("CATransaction"),"begin");
    FLAG(CLS("CATransaction"),"setDisableActions:",true);
}

static void commit(void) { ACTION(CLS("CATransaction"),"commit"); }

// CALayer coordinates are in points. Compute the crop in physical pixels
// with exactly the same fit/centering policy as on the other platforms.
static void place(Stage *s,Obj layer)
{
    if (!layer || s->index<0 || s->width<=0 || s->height<=0) return;
    Box area=box(0,0,s->width,s->height);
    if (s->px && s->py) {
        double scale=s->scale;
        int w=(int)(s->width*scale+0.5),h=(int)(s->height*scale+0.5);
        WdFit fit=s->options.plan.deck.steps[s->index].fit;
        WdBlit r=wd_fit((int)s->px,(int)s->py,w,h,fit);
        if (r.source.w>0 && r.source.h>0) {
            double sx=r.target.w/(r.source.w*scale),sy=r.target.h/(r.source.h*scale);
            area=box(r.target.x/scale-r.source.x*sx,r.target.y/scale-r.source.y*sy,
                     s->px*sx,s->py*sy);
        }
    }
    A1(void,layer,"setFrame:",Box,area);
}

void stage_size(Stage *s,double width,double height,double scale)
{
    s->width=width;
    s->height=height;
    s->scale=scale>0 ? scale : 1;
    begin();
    if (s->installed) place(s,s->visible);
    place(s,s->loading);
    commit();
}

static void sound(Stage *s)
{
    if (!s->player) return;
    bool mute=!s->active || !s->installed || !s->options.volume;
    A1(void,s->player,"setVolume:",float,(float)s->options.volume/100.0f);
    FLAG(s->player,"setMuted:",mute);
}

void stage_volume(Stage *s,int volume)
{
    if (volume<0 || volume>100) return;
    s->options.volume=volume;
    sound(s);
}

static void failed(Stage *s)
{
    stop_media(s);
    s->resume_time=(MediaTime){};
    s->index=wd_deck_skip(&s->options.plan.deck);
    s->accepted=s->installed=false;
    // One callback per attempt. A list of bad files cannot grow the stack.
    if (s->index>=0) schedule(s,10);
    else {
        schedule(s,-1);
        if (s->report) s->report(s,-1);
    }
}

static bool usable(MediaTime t)
{
    return (t.flags&1u) && !(t.flags&28u) && t.scale>0 &&
           t.value>0 && t.value<=(int64_t)t.scale*86400;
}

static void present(Stage *s,bool movie)
{
    begin();
    place(s,s->loading);
    if (!movie) PUT(s->root,"addSublayer:",s->loading);
    A1(void,s->loading,"setOpacity:",float,1.0f);
    remove_layer(&s->visible);
    s->visible=s->loading;
    s->loading=nullptr;
    s->visible_movie=movie;
    s->installed=true;
    s->resume_time=(MediaTime){};
    s->seek_until=0;
    s->waiting=false;
    commit();
    if (!s->accepted) {
        uint64_t ms=0;
        if (movie) {
            MediaTime t=wd_duration(s->item);
            if (usable(t))
                ms=(uint64_t)t.value*1000u/(unsigned)t.scale;
        }
        wd_deck_ready(&s->options.plan.deck,movie,ms,wd_now_ms(),wd_local_ms());
        s->accepted=true;
    }
    if (s->manual) {
        if (s->playing) ACTION(s->player,"pause");
        s->playing=false;
        wd_deck_tick(&s->options.plan.deck,wd_now_ms(),wd_local_ms(),false);
        schedule(s,-1);
    }
    sound(s);
    if (s->report) s->report(s,s->index);
    evaluate(s);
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

static void image_done(void *context)
{
    ImageJob *job=context;
    Stage *s=job->stage;
    bool current=job->generation==s->generation;
    s->loading_image=false;
    Obj pool=NEW("NSAutoreleasePool");
    if (current && !s->active && !s->manual) s->need_image=true;
    else if (current && !job->result) failed(s);
    else if (current) {
        s->px=(unsigned)oc.image_width(job->result);
        s->py=(unsigned)oc.image_height(job->result);
        s->loading=wd_keep(GET(CLS("CALayer"),"layer"));
        PUT(s->loading,"setContents:",job->result);
        present(s,false);
    }
    if (job->result) oc.release_cf(job->result);
    free(job);
    if ((s->active || s->manual) && s->need_image) start_image(s);
    wd_drop(pool);
}

static void image_work(void *context)
{
    ImageJob *job=context;
    Obj pool=NEW("NSAutoreleasePool");
    job->result=stage_image(job->file,job->size);
    wd_drop(pool);
    dispatch_async_f(dispatch_get_main_queue(),job,image_done);
}

static void start_image(Stage *s)
{
    if (s->loading_image) { s->need_image=true; return; }
    const char *path=s->options.plan.paths[s->index];
    size_t n=strlen(path)+1;
    ImageJob *job=malloc(sizeof(*job)+n);
    if (!job) { failed(s); return; }
    unsigned pixels=(unsigned)((s->width>s->height ? s->width : s->height)*s->scale+0.5);
    WdFit fit=s->options.plan.deck.steps[s->index].fit;
    if (fit==WD_CENTER) pixels=8192;
    if (fit==WD_COVER) pixels=pixels*3/2;
    if (pixels<512) pixels=512;
    if (pixels>8192) pixels=8192;
    *job=(ImageJob){s,s->generation,pixels,nullptr};
    memcpy(job->file,path,n);
    s->need_image=false;
    s->loading_image=true;
    dispatch_async_f(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT,0),job,image_work);
}

static void start_movie(Stage *s)
{
    Obj url=wd_file_url(s->options.plan.paths[s->index]);
    if (!url) { failed(s); return; }
    s->item=wd_keep(A1(Obj,CLS("AVPlayerItem"),"playerItemWithURL:",Obj,url));
    if (!s->item) { failed(s); return; }
    s->player=wd_keep(A1(Obj,CLS("AVPlayer"),"playerWithPlayerItem:",Obj,s->item));
    if (!s->player) { wd_drop(s->item); s->item=nullptr; failed(s); return; }
    FLAG(s->player,"setMuted:",true);
    FLAG(s->player,"setAutomaticallyWaitsToMinimizeStalling:",false);
    s->loading=wd_keep(A1(Obj,CLS("AVPlayerLayer"),"playerLayerWithPlayer:",Obj,s->player));
    if (!s->loading) { failed(s); return; }
    begin();
    PUT(s->loading,"setVideoGravity:",oc.resize);
    A1(void,s->loading,"setOpacity:",float,0.f);
    place(s,s->loading);
    if (s->visible)
        A2(void,s->root,"insertSublayer:below:",Obj,s->loading,Obj,s->visible);
    else PUT(s->root,"addSublayer:",s->loading);
    commit();
    s->waiting=true;
    s->playing=!usable(s->resume_time);
    s->deadline=wd_now_ms()+15000;
    if (s->playing) ACTION(s->player,"play");
    schedule(s,16);
}

static void prepare(Stage *s,int index)
{
    stop_media(s);
    schedule(s,-1);
    s->index=index;
    s->px=s->py=0;
    s->installed=false;
    if ((!s->active && !s->manual) || index<0) return;
    if (!s->options.plan.paths[index]) { failed(s); return; }
    if (s->options.video[index]) start_movie(s);
    else start_image(s);
}

static void next(Stage *s,int target)
{
    s->accepted=false;
    s->resume_time=(MediaTime){};
    prepare(s,target);
}

bool stage_apply(Stage *s,WdOptions *source)
{
    int index=wd_deck_start(&source->plan.deck,wd_plan_preset(&source->plan),wd_seed(),-1,wd_local_ms());
    if (index<0) return false;
    wd_plan_release(&s->options.plan);
    s->options=*source;
    wd_options_init(source);
    next(s,index);
    return true;
}

// UIKit may suspend the process before any scheduled timer can fire.
// Keep just the step and playback position, including on a manual pause.
void stage_background(Stage *s)
{
    if (s->active || s->manual || s->index<0) return;
    if (s->installed && s->player) {
        MediaTime t=wd_time_of(s->player,"currentTime");
        s->resume_time=usable(t) ? t : (MediaTime){};
    }
    schedule(s,-1);
    stop_media(s);
    remove_layer(&s->visible);
    s->installed=false;
}

static void evaluate(Stage *s)
{
    if (s->index<0) return;
    uint64_t now=wd_now_ms();
    if (!s->active && (!s->manual || s->installed)) {
        if (!s->player || !s->release_at) return;
        // A cancelled dispatch timer may have already queued a callback.
        if (now<s->release_at) { schedule(s,(int)(s->release_at-now)); return; }
        stage_background(s);
        return;
    }
    if (s->active && s->accepted && (s->installed || s->options.plan.mode==WD_DAILY || s->options.plan.deck.themed)) {
        int target=wd_deck_tick(&s->options.plan.deck,now,wd_local_ms(),true);
        if (target>=0) { next(s,target); return; }
    }
    if (s->waiting) {
        if (A0(long,s->item,"status")==2 || A0(long,s->player,"status")==2 || now>=s->deadline) {
            failed(s);
            return;
        }
        if (usable(s->resume_time)) {
            // Keep the layer hidden and muted until AVPlayer has sought to
            // the stored frame. Never wait indefinitely for an exact match.
            if (!s->seek_until) {
                if (A0(long,s->item,"status")!=1) { schedule(s,40); return; }
                MediaTime zero={0,1,1,0};
                A3(void,s->player,"seekToTime:toleranceBefore:toleranceAfter:",
                   MediaTime,s->resume_time,MediaTime,zero,MediaTime,zero);
                s->seek_until=now+2000;
                s->playing=true;
                ACTION(s->player,"play");
                schedule(s,16);
                return;
            }
            if (now<s->seek_until) {
                MediaTime t=wd_time_of(s->player,"currentTime");
                if (!usable(t) || (double)t.value/t.scale+0.05 <
                    (double)s->resume_time.value/s->resume_time.scale) {
                    schedule(s,18);
                    return;
                }
            }
        }
        if (!A0(bool,s->loading,"isReadyForDisplay")) {
            schedule(s,now+14500>=s->deadline ? 120 : 18);
            return;
        }
        Extent size=A0(Extent,s->item,"presentationSize");
        if (size.w>0 && size.h>0 && size.w<=65536 && size.h<=65536) {
            s->px=(unsigned)(size.w+0.5);
            s->py=(unsigned)(size.h+0.5);
        }
        present(s,true);
        return;
    }
    if (!s->installed) {
        if (!s->loading_image && !s->need_image) prepare(s,s->index);
        else if (s->need_image) start_image(s);
        return;
    }
    schedule(s,wd_deck_wait(&s->options.plan.deck,now));
}

static void arm_release(Stage *s)
{
    int delay=s->options.unload_seconds*1000;
    s->release_at=!s->active && !s->manual && s->player && delay ? wd_now_ms()+delay : 0;
    schedule(s,s->release_at ? delay : -1);
}

void stage_unload_after(Stage *s,int seconds)
{
    if (seconds<0 || seconds>WD_UNLOAD_MAX || seconds==s->options.unload_seconds) return;
    s->options.unload_seconds=seconds;
    if (s->timer && !s->active && !s->manual && s->player) arm_release(s);
}

void stage_activity(Stage *s,bool active,bool manual)
{
    manual=manual && !active;
    if (active==s->active && manual==s->manual) return;
    s->active=active;
    s->manual=manual;
    s->release_at=0;
    if (s->index<0) return;
    if (!active) {
        wd_deck_tick(&s->options.plan.deck,wd_now_ms(),wd_local_ms(),false);
        sound(s);
        if (!manual || s->installed) {
            if (s->player) ACTION(s->player,"pause");
            s->playing=false;
            s->seek_until=0;
            arm_release(s);
            return;
        }
        // A paused preview may have lost its layer in the background. Draw
        // a single frame with muted audio, then hold the clock in present().
    }
    if (s->player && !s->playing) {
        s->playing=!usable(s->resume_time);
        s->deadline=wd_now_ms()+15000;
        sound(s);
        if (s->playing) ACTION(s->player,"play");
    }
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
    if (s->active && s->accepted && s->options.plan.mode==WD_DAILY) evaluate(s);
}

void stage_move(Stage *s,int direction)
{
    if (s->index<0 || !s->active || s->options.plan.deck.count<2) return;
    int target=wd_deck_move(&s->options.plan.deck,direction);
    if (target>=0) next(s,target);
}

void stage_end(Stage *s,Obj item,bool error)
{
    if (s->index<0 || !s->player || item!=s->item) return;
    if (error || (s->waiting && !s->seek_until)) { failed(s); return; }
    if (s->seek_until) s->resume_time=(MediaTime){};
    if (s->active) evaluate(s);
    if (s->item!=item) return;
    MediaTime zero={0,1,1,0};
    A1(void,s->player,"seekToTime:",MediaTime,zero);
    if (s->active || (s->manual && s->waiting)) ACTION(s->player,"play");
}
