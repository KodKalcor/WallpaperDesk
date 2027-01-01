// Isolate timing, lifecycle, mute and seek decisions from platform drawing.
// This does not substitute for checking AVFoundation on real hardware.
#include "stage.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"stage:%d: %s\n",__LINE__,#x); exit(1); } } while (0)
typedef struct {
    bool playing,muted;
    float volume,opacity;
    uint64_t position;
} Object;
static Object objects[2048],test_root;
static unsigned used,seeks;
static int displayed=-1;
static uint64_t test_ms=1000;
static unsigned local=3000000;
static bool display_ready=true;
static long player_status=1;

static Obj name(const char *s) { (void)s; return &test_root; }
static Obj get(Obj obj,const char *key)
{
    (void)obj; (void)key;
    CHECK(used<2048);
    return &objects[used++];
}
static void action(Obj obj,const char *key)
{
    Object *o=obj;
    if (!o) return;
    if (!strcmp(key,"play")) o->playing=true;
    if (!strcmp(key,"pause")) o->playing=false;
}
static bool willing(Obj obj,const char *key) { CHECK(obj && !strcmp(key,"isReadyForDisplay")); return display_ready; }
static long status(Obj obj,const char *key) { CHECK(obj && !strcmp(key,"status")); return player_status; }
static Extent presentation(Obj obj,const char *key)
{
    CHECK(obj && !strcmp(key,"presentationSize"));
    return (Extent){1280,720};
}
static void flag(Obj obj,const char *key,bool value)
{
    if (obj && !strcmp(key,"setMuted:")) ((Object *)obj)->muted=value;
}
static Obj floating(Obj obj,const char *key,float value)
{
    Object *o=obj;
    CHECK(o && value>=0 && value<=1);
    if (!strcmp(key,"setVolume:")) o->volume=value;
    else if (!strcmp(key,"setOpacity:")) o->opacity=value;
    else CHECK(false);
    return o;
}
static Obj ignore(Obj obj,const char *key,...) { return get(obj,key); }
static void simulate_seek(Obj obj,const char *key,MediaTime t,MediaTime before,MediaTime after)
{
    CHECK(obj && !strcmp(key,"seekToTime:toleranceBefore:toleranceAfter:"));
    CHECK(!before.value && !after.value && before.scale && after.scale && t.scale);
    ((Object *)obj)->position=(uint64_t)t.value*1000/(unsigned)t.scale;
    seeks++;
}

static Obj source(Obj url,Obj options) { (void)options; return url; }
static Obj thumbnail(Obj obj,size_t i,Obj options) { (void)i; (void)options; return obj; }
static size_t width(Obj obj) { (void)obj; return 1280; }
static size_t height(Obj obj) { (void)obj; return 720; }
static void drop(Obj obj) { (void)obj; }
Apple oc={.class_named=name,.image_source=source,.thumbnail=thumbnail,.image_width=width,
          .image_height=height,.release_cf=drop};
Obj wd_keep(Obj x) { return x; }
void wd_drop(Obj x) { (void)x; }
Obj wd_file_url(const char *path) { return path && *path ? &test_root : nullptr; }
Obj wd_media_asset(const char *path) { return wd_file_url(path); }
static Obj short_item;
MediaTime wd_duration(Obj item) { CHECK(item); return (MediaTime){item==short_item ? 1000 : 10000,1000,1,0}; }
MediaTime wd_time_of(Obj obj,const char *key)
{
    CHECK(obj && !strcmp(key,"currentTime"));
    return (MediaTime){(int64_t)((Object *)obj)->position,1000,1,0};
}
static void did_show(Stage *s,int i) { (void)s; displayed=i; }
void wd_options_init(WdOptions *o)
{
    *o=(WdOptions){.unload_seconds=WD_UNLOAD_DEFAULT,.sync_hidden=true,.fade_ms=WD_FADE_DEFAULT};
}
uint64_t wd_now_ms(void) { return test_ms; }
unsigned wd_local_ms(void) { return local; }
uint32_t wd_seed(void) { return 1234; }
#undef A0
#undef A1
#undef A2
#undef A3
#undef FLAG
#define A0(T,obj,s) _Generic((T *)0,Obj *:get,void *:action,bool *:willing,long *:status,Extent *:presentation)((obj),(s))
#define A1(T,obj,s,a,x) ((T)_Generic((a *)0,float *:floating,default:ignore)((obj),(s),(x)))
#define A2(T,obj,s,a,x,b,y) ((void)(obj),(void)(s),(void)(x),(void)(y))
#define A3(T,obj,s,a,x,b,y,c,z) simulate_seek(obj,s,x,y,z)
#define FLAG(obj,s,x) flag(obj,s,x)
#include "stage.c"

static void drain(void)
{
    int calls=0;
    while (count) {
        CHECK(++calls<100);
        Call call=queue[0];
        memmove(queue,queue+1,--count*sizeof(*queue));
        call.work(call.context);
    }
}

static void tick(unsigned dt)
{
    test_ms+=dt;
    local=(local+dt)%WD_DAY;
    timer.work(timer.context);
    drain();
}

static void setup(Stage *s,unsigned video,bool sync,int fade)
{
    WdOptions o;
    wd_options_init(&o);
    o.volume=60;
    o.sync_hidden=sync;
    o.fade_ms=fade;
    CHECK(wd_plan_add(&o.plan,"one",10,0,WD_COVER));
    CHECK(wd_plan_add(&o.plan,"two",10,1,WD_CONTAIN));
    o.video[0]=(video&1)!=0;
    o.video[1]=(video&2)!=0;
    CHECK(stage_apply(s,&o));
    drain();
    if (!s->front->ready) tick(16);
    CHECK(s->front->ready && s->accepted && displayed==0);
}

static void manual(Stage *s)
{
    setup(s,3,false,0);
    Object *a=s->front->player;
    CHECK(a->playing && !a->muted);
    tick(2350); a->position=2350;
    stage_activity(s,false,true);
    CHECK(!a->playing && a->muted && !s->release_at && scheduled==-1);
    tick(120000);
    CHECK(wd_deck_wait(&s->options.plan.deck,test_ms)==WD_STAY);
    stage_activity(s,false,false);
    CHECK(s->release_at==test_ms+30000);
    tick(29000);
    CHECK(s->front->player && scheduled==1000*NSEC_PER_MSEC);
    stage_unload_after(s,0);
    CHECK(!s->release_at && scheduled==-1);
    tick(60000);
    stage_unload_after(s,1);
    tick(900); CHECK(s->front->player);
    tick(110);
    CHECK(!s->front->player && !s->front->ready && s->accepted && position(s->front)==2350);
    player_status=0;
    stage_activity(s,true,false);
    CHECK(s->front->player && !s->front->playing && !s->front->ready);
    tick(1200);
    CHECK(!s->front->ready && !seeks);
    player_status=1;
    tick(1);
    CHECK(!s->front->ready && position(s->front)==2350 && seeks==1);
    display_ready=false;
    tick(300);
    CHECK(!s->front->ready && wd_deck_wait(&s->options.plan.deck,test_ms)==WD_STAY);
    display_ready=true;
    tick(40);
    CHECK(s->front->ready && s->front->playing && displayed==0 && position(s->front)==2350);
    CHECK(wd_deck_wait(&s->options.plan.deck,test_ms)==7650);
    tick(7649); CHECK(s->front->index==0);
    tick(1); tick(16); CHECK(s->front->index==1 && displayed==1);
    stage_clear(s);
}

static void transitions(Stage *s,unsigned video)
{
    setup(s,video,true,5000);
    tick(4250);
    tick(16);
    CHECK(s->back->ready && !s->back->playing && !s->weight);
    tick(734);
    tick(2500);
    CHECK(s->weight==WD_UNITY/2);
    Object *a=s->front->player,*b=s->back->player,*surface=s->back->surface;
    CHECK(surface && surface->opacity==.5f);
    if (a) CHECK(a->playing && !a->muted && a->volume==.3f);
    if (b) CHECK(b->playing && !b->muted && b->volume==.3f);
    stage_activity(s,false,true);
    tick(35000);
    CHECK(s->weight==WD_UNITY/2 && (!a || (!a->playing && a->muted)) &&
          (!b || (!b->playing && b->muted)));
    stage_activity(s,true,false);
    tick(2500);
    CHECK(s->front->index==1 && displayed==1 && s->front->surface==surface);
    CHECK(wd_deck_wait(&s->options.plan.deck,test_ms)==5000);
    stage_move(s,-1);
    tick(16); tick(300);
    CHECK(displayed==0 && s->front->index==0);
}

static void sync_test(Stage *s)
{
    setup(s,3,true,5000);
    uint64_t origin=test_ms;
    Object *a=s->front->player;
    a->position=1200;
    tick(1200);
    stage_activity(s,false,false);
    tick(800);
    stage_activity(s,true,false);
    tick(10); tick(20);
    CHECK(a==s->front->player && a->position==2000 && a->playing);
    stage_unload_after(s,1);
    stage_activity(s,false,false);
    tick(5500);
    CHECK(!s->front->player && !s->back->player);
    stage_activity(s,true,false);
    tick(16); tick(16); tick(16); tick(16);
    CHECK(s->front->ready && s->back->ready && s->front->playing && s->back->playing);
    CHECK(position(s->front)==7546 && position(s->back)==2546);
    CHECK(s->weight==wd_weight((unsigned)(test_ms-origin-5000),5000));
    CHECK(s->transition.blend.end.deadline==origin+10000);
    stage_activity(s,false,false);
    tick(3700);
    stage_activity(s,true,false);
    tick(16); tick(16);
    CHECK(s->front->index==1 && position(s->front)==6310 && position(s->back)==1310);
    CHECK(s->transition.blend.end.deadline==origin+15000);
    stage_activity(s,false,true);
    stage_activity(s,false,false);
    stage_background(s);
    tick(60000);
    stage_activity(s,false,true);
    tick(16); tick(16);
    CHECK(s->front->ready && s->front->index==1 && !s->front->playing && position(s->front)==6310);
    stage_activity(s,true,false);
    stage_clear(s);
    drain();
    tick(20000);
    CHECK(!s->front->player && !s->back->player && !s->accepted && scheduled==-1);
}

static void short_loop(Stage *s)
{
    setup(s,3,true,4000);
    uint64_t origin=test_ms;
    stage_unload_after(s,1);
    s->media[1]=1000;
    tick(700);
    stage_activity(s,false,false);
    tick(7650);
    CHECK(!s->front->player && !s->back->player);
    stage_activity(s,true,false);
    short_item=s->back->item;
    CHECK(short_item);
    tick(0); tick(16); tick(16);
    CHECK(s->front->ready && s->back->ready && s->back->playing);
    CHECK(position(s->front)==8350 && position(s->back)==350);
    CHECK(s->weight==wd_weight((unsigned)(test_ms-origin-6000),4000));
    CHECK(s->transition.blend.end.deadline==origin+10000);
    stage_activity(s,false,false);
    tick(618);
    stage_activity(s,true,false);
    tick(0); tick(16); tick(16);
    CHECK(s->front->playing && s->back->playing);
    CHECK(position(s->front)==9000 && position(s->back)==0);
    CHECK(s->weight==wd_weight((unsigned)(test_ms-origin-6000),4000));
    short_item=nullptr;
    stage_clear(s);
    drain();
}

static void slow_restore(Stage *s)
{
    setup(s,3,true,2000);
    uint64_t origin=test_ms;
    stage_unload_after(s,1);
    tick(700);
    stage_activity(s,false,false);
    tick(8150);
    CHECK(!s->front->player && !s->back->player);
    player_status=0;
    stage_activity(s,true,false);
    Object *out=s->front->player,*in=s->back->player;
    CHECK(out && in && out->muted && in->muted && !out->playing && !in->playing);
    tick(450);
    player_status=1;
    tick(20);
    CHECK(out->position==9320 && in->position==1320);
    display_ready=false;
    tick(610);
    CHECK(!s->front->ready && !s->back->ready && out->muted && in->muted);
    display_ready=true;
    tick(160);
    CHECK(s->front->player==in && !s->back->player && !in->playing && out->muted);
    tick(0); tick(16);
    CHECK(in->position==2090 && in->playing && !in->muted && !out->playing);
    CHECK(s->front->index==1 && displayed==1 && !s->weight && !s->rebuilding);
    CHECK(s->options.plan.deck.timer.deadline==origin+18000);
    // Hide halfway through another cold start. Returning a second time
    // must count both gaps, including the first 300 ms of preparation.
    stage_activity(s,false,false);
    tick(1400);
    player_status=0;
    stage_activity(s,true,false);
    tick(300);
    stage_activity(s,false,false);
    tick(540);
    player_status=1;
    stage_activity(s,true,false);
    tick(16); tick(16);
    CHECK(s->front->ready && s->front->playing && s->front->index==1);
    CHECK(position(s->front)==4346 && s->options.plan.deck.timer.deadline==origin+18000);
    stage_clear(s);
    drain();
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    Stage s={};
    stage_open(&s,&test_root,did_show);
    stage_size(&s,800,600,1.5);
    manual(&s);
    for (unsigned i=0;i<4;i++) transitions(&s,i);
    sync_test(&s);
    short_loop(&s);
    slow_restore(&s);
    puts("Stage simulation passed: four overlap types, two gains, pause, release, seek and hidden clocks");
    return 0;
}
