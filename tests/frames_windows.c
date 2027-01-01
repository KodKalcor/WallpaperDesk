// tools/test-desktop-clock.ps1 supplies synthetic local videos. This uses
// the controller and two real hosts with a single simulated 640x360 output.
// Compare encoded row markers with one QPC origin across repeated covers.
#include "control.h"
#include "clock_events.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"desktop-clock:%d %s (error %lx)\n", \
    __LINE__,#x,(DWORD)s->error); goto done; } } while (0)
static Slot *const s=&app.slots[0];
static uint64_t origin;
static uint64_t return_deadline;
static int64_t ids[2];
static bool short_loop,windows,past_end,audio,delayed_seek;
static unsigned reopened;
static int defer_until;

static int64_t import(const WCHAR *path)
{
    WdSource *source=calloc(1,sizeof(*source));
    WdPoster *poster=calloc(1,sizeof(*poster));
    bool ok=source && poster && GetFullPathNameW(path,WD_PATH,source->path,nullptr) &&
        wd_probe_source(app.job,source,poster,nullptr)==S_OK;
    if (ok) {
        int64_t actual=source->duration;
        HRESULT hr=wd_store_lookup(app.db,&source->stamp,&source->id);
        if (hr==S_OK) {
            ok=wd_store_get(app.db,source->id,source)==S_OK;
            printf("Existing item %lld, catalog %lld ms, measured %lld ms\n",source->id,
                   source->duration/WD_MS_100NS,actual/WD_MS_100NS);
        } else ok=hr==S_FALSE && wd_store_add(app.db,source,poster,0)==S_OK;
    }
    int64_t id=ok ? source->id : 0;
    free(source);
    free(poster);
    return id;
}

static LONG player_state(const WdChild *child)
{
    return child->shared ? child->shared->state : -1;
}

// Only report the trace on failure. In particular, a missed overlap may be
// caused by a late decoder crossing the deadline or by a different cursor.
static bool wait_for(int row,bool overlap)
{
    typedef struct {
        int64_t current,wanted,deadline;
        LONG state[3],error;
        bool pending,catching,early,started;
    } Stage;
    struct { uint64_t time; Stage view; } changes[64];
    unsigned n=0;
    uint64_t limit=GetTickCount64()+9000;
    do {
        wd_refresh();
        if (return_deadline && wd_clock_ms()>=return_deadline) {
            fprintf(stderr,"Requested overlap ended at %llu ms before the pair was observed\n",
                    return_deadline-origin);
            break;
        }
        if (s->active && s->saved.id==ids[row] && !s->catching_up && !app.change &&
            s->player.shared && s->player.shared->state==WD_PLAYING &&
            (overlap ? s->early && s->blend.started && s->stage.shared &&
             s->stage.shared->state==WD_PLAYING && s->stage.shared->opacity>0 :
             !s->pending || (s->early && !s->blend.started))) return true;
        const WdTimer *end=s->catching_up && s->queued ? &s->queued->timer :
                           s->early ? &s->blend.end : s->active ? &s->active->timer : nullptr;
        Stage view={.current=s->saved.id,.wanted=s->wanted.id,
            .deadline=end && end->running ? (int64_t)end->deadline : 0,
            .state={player_state(&s->player),player_state(&s->stage),player_state(&s->companion)},
            .error=s->error,.pending=s->pending,.catching=s->catching_up,
            .early=s->early,.started=s->blend.started};
        const Stage *last=n ? &changes[(n-1)%WD_LEN(changes)].view : nullptr;
        if (!last || last->current!=view.current || last->wanted!=view.wanted ||
            last->deadline!=view.deadline || last->error!=view.error ||
            last->pending!=view.pending || last->catching!=view.catching ||
            last->early!=view.early || last->started!=view.started ||
            memcmp(last->state,view.state,sizeof(view.state))) {
            unsigned index=n++%WD_LEN(changes);
            changes[index].time=wd_clock_ms();
            changes[index].view=view;
        }
        Sleep(3);
    } while (GetTickCount64()<limit);
    for (unsigned j=n>WD_LEN(changes) ? n-WD_LEN(changes) : 0;j<n;j++) {
        const Stage *v=&changes[j%WD_LEN(changes)].view;
        uint64_t at=changes[j%WD_LEN(changes)].time;
        fprintf(stderr,"  at %lld ms, assets %lld/%lld, player/stage/companion %ld/%ld/%ld, "
                "pending %d catch-up %d early %d fade %d, deadline in %lld ms, error %#lx\n",
                (int64_t)(at-origin),v->current,v->wanted,v->state[0],v->state[1],v->state[2],
                v->pending,v->catching,v->early,v->started,v->deadline ? v->deadline-(int64_t)at : 0,
                (DWORD)v->error);
    }
    fprintf(stderr,"Wait ended at %lld ms, requested row %d overlap %d, actual id %lld, "
            "pending %d early %d seeking %d, blend %d, remaining %llu ms\n",
            (long long)(wd_clock_ms()-origin),row,overlap,(long long)s->saved.id,s->pending,
            s->early,s->catching_up,s->blend.started,(unsigned long long)(s->active ?
            wd_timer_left(s->early ? &s->blend.end : &s->active->timer,wd_clock_ms()) : 0));
    return false;
}

static WdTimings *metrics(WdChild *child)
{
    if (!child->shared || child->shared->mode!=WD_MODE_TEST) return nullptr;
    return (WdTimings *)(child->shared+1);
}

static uint64_t picture(WdChild *child,bool first)
{
    WdTimings *t=metrics(child);
    if (!t) return 0;
    return (uint64_t)InterlockedCompareExchange64(first ? &t->first_picture : &t->picture,0,0);
}

static bool check_mark(WdChild *child,int row,int start,uint64_t mark,const char *label)
{
    int id=(int)(mark&65535)-1;
    int64_t ms=(int64_t)(mark>>16)-(int64_t)origin;
    int64_t frame=(id&255)*40;
    int64_t error=frame-(ms-start);
    if (short_loop && row==1) {
        if (frame>=1000) return false;
        error%=1000;
        if (error>500) error-=1000;
        if (error<-500) error+=1000;
    }
    printf("  %s %c at %lld ms, rendered %lld ms, error %+lld ms\n",
           label,'A'+row,ms,frame,error);
    return child->shared && child->shared->source.id==ids[row] && id>=0 && id/256==row &&
           frame<10000 && error>=-135 && error<=70;
}

static bool check_picture(WdChild *child,int row,int start,bool first)
{
    return check_mark(child,row,start,picture(child,first),first ? "first" : "later");
}

static bool stall(int delay,bool pair)
{
    // A cold return can finish the transition during cover()'s second
    // observation. Validate both mappings before touching either player.
    WdTimings *a=metrics(&s->player);
    WdTimings *b=pair ? metrics(&s->stage) : nullptr;
    if (!a || (pair && (!b || !s->early || !s->blend.started))) return false;
    uint64_t before=wd_clock_ms(),first=0,second=0;
    InterlockedExchange64(&a->recovered_picture,0);
    InterlockedExchange(&a->stall_ms,delay);
    if (b) {
        InterlockedExchange64(&b->recovered_picture,0);
        InterlockedExchange(&b->stall_ms,delay);
    }
    // Don't read either mapping after a controller tick that could retire
    // the outgoing host. Both decoders keep their own presentation clocks.
    do {
        Sleep(3);
        first=(uint64_t)InterlockedCompareExchange64(&a->recovered_picture,0,0);
        if (b) second=(uint64_t)InterlockedCompareExchange64(&b->recovered_picture,0,0);
    } while ((!first || (b && !second)) && wd_clock_ms()-before<(unsigned)delay+1500);
    printf("Player stalled for %d ms on %s\n",delay,pair ? "both layers" : "one layer");
    if ((first>>16)<before+delay || (b && (second>>16)<before+delay)) return false;
    if (delay<1000 && (!a->expired || (b && !b->expired))) return false;
    int loop=(int)(((first>>16)-origin)/10000)*10000;
    bool ok=check_mark(&s->player,0,loop,first,"recovered");
    int start=10000-(int)app.prefs.fade_ms;
    if (b && !check_mark(&s->stage,1,start,second,"recovered")) ok=false;
    Sleep(180);
    if (picture(&s->player,false)==first || !check_picture(&s->player,0,loop,false)) ok=false;
    if (b && (picture(&s->stage,false)==second || !check_picture(&s->stage,1,start,false))) ok=false;
    for (int i=0;i<=(int)pair;i++) {
        WdChannel *ch=(i ? &s->stage : &s->player)->shared;
        int64_t pts=InterlockedCompareExchange64(&ch->last_pts,0,0)/WD_MS_100NS;
        int64_t clock=wd_clock_ms()-InterlockedCompareExchange64(&ch->media_origin_ms,0,0);
        printf("  PTS %lld ms, expected %lld ms on the continuous media clock\n",pts,clock);
        if (pts<clock-140 || pts>clock+70) ok=false;
    }
    return ok;
}

static void until(int point)
{
    uint64_t now=wd_clock_ms();
    if (now<origin+point) Sleep((DWORD)(origin+point-now));
}

static int64_t sent(WdChild *child)
{
    return child->shared ? InterlockedCompareExchange64(&child->shared->audio_frames,0,0) : 0;
}

static int64_t since_reveal(volatile LONG64 *event,int show)
{
    int64_t at=InterlockedCompareExchange64(event,0,0);
    // A negative value belongs to a previous visit or to preroll.
    return at ? at-(int64_t)origin-show : INT64_MIN;
}

static void sound_trace(WdChild *child,int show,int64_t previous)
{
    WdTimings *t=metrics(child);
    WdChannel *ch=child->shared;
    if (!ch || !t) return;
    fprintf(stderr,"  audio PID %lu at %+lld ms, decoder %+lld, closed %+lld, endpoint %+lld, "
            "PCM %+lld, frames %lld -> %lld, sound %ld/%08lx, volume %ld, gain %ld\n",
            GetProcessId(child->process),(int64_t)wd_clock_ms()-(int64_t)origin-show,
            since_reveal(&t->decoder_ms,show),since_reveal(&t->decoder_closed_ms,show),
            since_reveal(&t->endpoint_ms,show),since_reveal(&t->first_audio_ms,show),
            previous,sent(child),ch->sound,(DWORD)ch->sound_error,ch->volume,ch->gain);
}

// The fixtures contain only silence. Check actual WASAPI submissions and
// the gains applied to them without modifying or recording system sound.
static bool sound_after(int show,int64_t lower,int64_t upper,bool overlap)
{
    int a=-1,b=-1;
    uint64_t begin=wd_clock_ms(),end=begin+180,prior=begin,gap=0;
    unsigned samples=0;
    do {
        uint64_t now=wd_clock_ms();
        if (now-prior>gap) gap=now-prior;
        prior=now;
        ++samples;
        int elapsed=(int)(now-origin)-show;
        if (a<0 && sent(&s->player)>lower) a=elapsed;
        if (overlap && b<0 && sent(&s->stage)>upper) b=elapsed;
        Sleep(3);
    } while (wd_clock_ms()<end);
    WdChannel *first=s->player.shared,*second=overlap ? s->stage.shared : nullptr;
    if (!first || (overlap && !second)) return false;
    LONG g=first->gain,h=second ? second->gain : 0;
    printf("  First PCM after %d/%d ms, gains %ld + %ld\n",a,b,g,h);
    bool ok=a>=0 && first->sound==WD_SOUND_PLAYING && g>0 &&
        (!overlap ? g==WD_UNITY : b>=0 && second->sound==WD_SOUND_PLAYING && h>0 &&
         h<WD_UNITY && labs(g+h-WD_UNITY)<WD_UNITY/16);
    if (!ok) {
        uint64_t now=wd_clock_ms();
        if (now-prior>gap) gap=now-prior;
        fprintf(stderr,"  audio check after %lld ms, %u samples over %llu ms, max gap %llu ms\n",
                (int64_t)begin-(int64_t)origin-show,samples,now-begin,gap);
        // Keep the 180 ms verdict. A second trace distinguishes delayed
        // activation from a lost cue without turning either into a pass.
        sound_trace(&s->player,show,lower);
        if (overlap) sound_trace(&s->stage,show,upper);
        Sleep(500);
        sound_trace(&s->player,show,lower);
        if (overlap) sound_trace(&s->stage,show,upper);
    }
    return ok;
}

static bool cover(int hide,int show,int row,int start,bool overlap,bool resident)
{
    bool ok=false;
    CHECK(wd_clock_ms()<origin+hide);
    until(hide);
    DWORD previous=GetProcessId(s->player.process);
    DWORD top=(resident || audio || return_deadline) && s->early && s->stage.process ?
              GetProcessId(s->stage.process) : 0;
    bool started=top && s->blend.started;
    bool loading=top && !resident && !started && player_state(&s->stage)==WD_LOADING;
    if (windows) { CHECK(wd_clock_change(true)); }
    else app.covered[0]=true;
    uint64_t notified=wd_clock_ms();
    wd_refresh();
    CHECK(s->hidden.running);
    until(hide+150);
    wd_refresh();
    LONG upper_state=player_state(&s->stage);
    if (player_state(&s->player)!=WD_FROZEN ||
        (top && upper_state!=(started ? WD_FROZEN : WD_PREPARED) && !(loading && upper_state==WD_LOADING)))
        fprintf(stderr,"Cover requested at %d ms, notified at %llu ms, checked at %llu ms, states %ld/%ld\n",
                hide,notified-origin,wd_clock_ms()-origin,player_state(&s->player),player_state(&s->stage));
    CHECK(s->player.shared && s->player.shared->state==WD_FROZEN);
    uint64_t last=picture(&s->player,false);
    uint64_t other=picture(&s->stage,false);
    int64_t lower=sent(&s->player),upper=sent(&s->stage);
    if (top) {
        CHECK(s->stage.shared);
        if (started) CHECK(s->stage.shared->state==WD_FROZEN && other);
        else CHECK((upper_state==WD_PREPARED || (loading && upper_state==WD_LOADING)) &&
                   !s->stage.shared->frames);
    }
    until(hide+350);
    wd_refresh();
    CHECK(last==picture(&s->player,false));
    if (top) CHECK(other==picture(&s->stage,false));
    if (audio) {
        CHECK(!s->player.shared->volume && sent(&s->player)==lower);
        CHECK(!resident || top);
        if (top) CHECK(!s->stage.shared->volume && sent(&s->stage)==upper);
        if (top && !started) {
            WdTimings *t=metrics(&s->stage);
            CHECK(t && !upper && !InterlockedCompareExchange64(&t->endpoint_ms,0,0));
            int64_t opened=InterlockedCompareExchange64(&t->decoder_ms,0,0);
            int64_t closed=InterlockedCompareExchange64(&t->decoder_closed_ms,0,0);
            printf("  Covered preroll: decoder %lld, released %lld, no device or samples\n",opened,closed);
            // A cover can arrive before preroll has even opened the audio
            // reader. An explicitly prepared resident layer must release it.
            CHECK((loading || opened) && closed>=opened && !s->stage.shared->frames);
        }
    }
    if (!resident) {
        until(hide+1150);
        wd_refresh();
        CHECK(!s->player.process && !s->stage.process && s->hidden.running);
    }
    until(show);
    if (delayed_seek && overlap) {
        CHECK(resident && started && s->stage.shared);
        WdTimings *a=metrics(&s->player),*b=metrics(&s->stage);
        CHECK(a && b);
        InterlockedExchange(&a->seek_stall_ms,short_loop ? 530 : 1150);
        InterlockedExchange(&b->seek_stall_ms,short_loop ? 530 : 1150);
    }
    if (windows) { CHECK(wd_clock_change(false)); }
    else app.covered[0]=false;
    wd_refresh();
    printf("Cover %d to %d ms, requested position %llu ms, stored remainder %llu ms\n",
           hide,show,(unsigned long long)s->seek_ms,(unsigned long long)s->hidden_left);
    HANDLE successor=nullptr;
    DWORD pair[2]={};
    if (defer_until) {
        // Simulate a delayed controller notification after both processes
        // have launched. Neither layer is allowed to play in the meantime.
        CHECK(!resident && s->stage.process && s->companion.process && s->queued);
        CHECK(s->queued->timer.running && s->queued->timer.deadline<origin+defer_until);
        until(defer_until);
        CHECK(s->stage.shared->state==WD_PREPARED && s->companion.shared->state==WD_PREPARED);
        CHECK(!s->stage.shared->frames && !s->companion.shared->frames);
        CHECK(!sent(&s->stage) && !sent(&s->companion));
        if (s->companion.shared->source.id==ids[row]) successor=s->companion.process;
        if (overlap && s->stage.shared->source.id==ids[row] &&
            s->companion.shared->source.id==ids[1-row]) {
            pair[0]=GetProcessId(s->stage.process);
            pair[1]=GetProcessId(s->companion.process);
            CHECK(pair[0] && pair[1] && pair[0]!=pair[1]);
        }
        printf("  Prepared %lld/%lld, dispatch at %llu ms, previous deadline %llu ms\n",
               s->stage.shared->source.id,s->companion.shared->source.id,
               wd_clock_ms()-origin,s->queued->timer.deadline-origin);
    }
    if (show==17980 && s->companion.process && !s->stage.process) {
        successor=s->companion.process;
        CHECK(s->queued && s->blend_wake==s->queued->timer.deadline);
        CHECK(s->companion.shared->source.id==ids[row]);
        puts("Last interval: prepared only the successor");
    }
    DWORD successor_id=successor ? GetProcessId(successor) : 0;
    CHECK(wait_for(row,overlap));
    printf("Uncovered at %d ms, ready after %lld ms\n",show,(int64_t)wd_clock_ms()-(int64_t)origin-show);
    if (resident && top) {
        DWORD current=GetProcessId(s->player.process);
        DWORD stage=s->stage.process ? GetProcessId(s->stage.process) : 0;
        bool kept=current==previous ? top==stage : current==top;
        printf("  Resident players %lu/%lu -> %lu/%lu %s\n",previous,top,current,stage,
               kept ? "reused" : "reopened");
        if (!kept) ++reopened;
    } else if (resident) CHECK(previous==GetProcessId(s->player.process));
    if (successor) CHECK(successor_id && s->player.process==successor &&
                         GetProcessId(s->player.process)==successor_id);
    if (pair[0]) {
        DWORD first=GetProcessId(s->player.process),second=GetProcessId(s->stage.process);
        printf("  Prepared pair %lu/%lu -> %lu/%lu\n",pair[0],pair[1],first,second);
        CHECK(first==pair[0] && second==pair[1]);
    }
    CHECK(check_picture(&s->player,row,start,true));
    int incoming=start+10000-(int)app.prefs.fade_ms;
    if (overlap) CHECK(check_picture(&s->stage,1-row,incoming,true));
    if (audio) {
        int64_t base=GetProcessId(s->player.process)==top ? upper : lower;
        CHECK(sound_after(show,resident ? base : 0,resident ? upper : 0,overlap));
    } else Sleep(180);
    if (past_end && overlap && !start) until(10100);
    wd_refresh();
    if (overlap && s->saved.id==ids[1-row]) {
        // A slow cold start can put the second measurement past the end
        // of the transition. Verify that only the correct successor remains.
        CHECK(wd_clock_ms()>=origin+start+10000);
        CHECK(!s->early && !s->blend.started);
        CHECK(check_picture(&s->player,1-row,incoming,false));
        CHECK(s->player.shared->state==WD_PLAYING && s->player.shared->opacity==255);
        puts("Later measurement: transition completed, successor at full opacity");
        ok=true;
        goto done;
    }
    CHECK(check_picture(&s->player,row,start,false));
    if (overlap) {
        if (delayed_seek) {
            WdTimings *a=metrics(&s->player),*b=metrics(&s->stage);
            CHECK(a && b);
            CHECK(!a->seek_stall_ms && !b->seek_stall_ms);
            CHECK(!a->rebased && !b->rebased);
            if (short_loop) {
                WdChannel *ch=s->stage.shared;
                int64_t pts=InterlockedCompareExchange64(&ch->last_pts,0,0)/WD_MS_100NS;
                int64_t clock=wd_clock_ms()-InterlockedCompareExchange64(&ch->media_origin_ms,0,0);
                printf("  Delayed loop PTS %lld ms, expected %lld ms\n",pts,clock);
                CHECK(pts>=1000 && pts>=clock-140 && pts<=clock+70);
            }
        }
        CHECK(check_picture(&s->stage,1-row,incoming,false));
        int64_t expected=((int64_t)wd_clock_ms()-(int64_t)origin-incoming)*255/app.prefs.fade_ms;
        int64_t alpha=s->stage.shared->opacity;
        printf("  Windows opacity %lld/255, expected %lld/255\n",alpha,expected);
        CHECK(llabs(expected-alpha)<12);
        if (top || audio) {
            int64_t at=wd_clock();
            uint64_t a=InterlockedCompareExchange64(&s->player.shared->envelope,0,0);
            uint64_t b=InterlockedCompareExchange64(&s->stage.shared->envelope,0,0);
            CHECK(!(a&WD_GAIN_HOLD) && !(b&WD_GAIN_HOLD) && (b&WD_GAIN_IN));
            CHECK(wd_channel_gain(a,at)+wd_channel_gain(b,at)==WD_UNITY);
            CHECK(llabs(expected-(int64_t)wd_channel_gain(b,at)*255/WD_UNITY)<12);
        }
    }
    ok=true;
done:
    return ok;
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    if (!GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)) return 2;
    if (argc==3 && !wcscmp(argv[1],L"--panels")) return wd_clock_panels(argv[2]);
    windows=argc>3 && !wcscmp(argv[argc-1],L"--windows");
    if (windows) --argc;
    audio=argc>3 && !wcscmp(argv[argc-1],L"--silent-track");
    if (audio) --argc;
    bool deferred=argc>3 && !wcscmp(argv[argc-1],L"--late-return");
    if (deferred) --argc;
    int cycles=0;
    if (argc>=5 && !wcscmp(argv[argc-2],L"--skip-cycles")) {
        if (!wcscmp(argv[argc-1],L"1")) cycles=1;
        else if (!wcscmp(argv[argc-1],L"2")) cycles=2;
        else return 2;
        argc-=2;
        deferred=true;
    }
    int covers=0;
    if (argc>=5 && !wcscmp(argv[argc-2],L"--covers")) {
        WCHAR *end;
        long n=wcstol(argv[argc-1],&end,10);
        if (*end || n<1 || n>10000) return 2;
        covers=(int)n;
        argc-=2;
    }
    bool late_test=argc>3 && !wcscmp(argv[argc-1],L"--late-cadence");
    bool cadence=late_test || (argc>3 && !wcscmp(argv[argc-1],L"--cadence"));
    if (cadence) --argc;
    bool uncued=argc>3 && !wcscmp(argv[argc-1],L"--uncued");
    if (uncued) --argc;
    bool preroll=argc>3 && !wcscmp(argv[argc-1],L"--preroll");
    if (preroll) --argc;
    delayed_seek=argc>3 && !wcscmp(argv[argc-1],L"--delayed-seek");
    if (delayed_seek) --argc;
    bool resident=argc>3 && !wcscmp(argv[argc-1],L"--resident");
    if (resident) --argc;
    if (delayed_seek && !resident) return 2;
    if (audio && !resident && !preroll && !cadence && !covers && !deferred) return 2;
    past_end=argc>3 && !wcscmp(argv[argc-1],L"--past-end");
    if (past_end) --argc;
    bool stalls=argc>3 && !wcscmp(argv[argc-1],L"--stall");
    if (stalls) --argc;
    short_loop=argc==4 && !wcscmp(argv[3],L"--short-loop");
    if (!short_loop && argc!=3) return 2;
    if ((covers || deferred) && (resident || preroll || cadence || past_end || uncued || stalls)) return 2;
    if (deferred && covers) return 2;
    if (windows && !wd_clock_open()) { wd_clock_close(); return 1; }
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) {
        if (windows) wd_clock_close();
        return 2;
    }
    int result=1;
    app.headless=true;
    app.count=app.total=wd_outputs(app.displays);
    CHECK(app.count==2 && app.displays[0].bounds.w==640 && app.displays[0].bounds.h==360);
    app.topology=1;
    for (int i=0;i<2;i++) app.links[i]=(Link){.owner=i,.members=1u<<i};
    app.prefs=wd_defaults();
    app.prefs.sound=audio;
    app.prefs.speaker=0;
    app.prefs.fade_ms=!cadence && (short_loop || resident || preroll || uncued || deferred) ? 4000 : 2000;
    if (covers) app.prefs.fade_ms=5000;
    if (cycles) app.prefs.fade_ms=2000;
    app.prefs.unload_seconds=resident || preroll ? 30 : 1;
    app.db=wd_store_open();
    app.job=wd_job();
    CHECK(app.db && app.job && app.prefs.sync_hidden);
    for (int i=0;i<2;i++) {
        ids[i]=import(argv[i+1]);
        CHECK(ids[i]>0);
    }
    WdPlaylist plan={.info={.name=L"Видимые кадры",.count=2,.mode=WD_LOOP},
        .steps={{ids[0],0,0,WD_STRETCH},{ids[1],0,0,WD_STRETCH}}};
    if (short_loop) plan.steps[1].seconds=10;
    if (covers || deferred) plan.steps[0].seconds=plan.steps[1].seconds=10;
    if (cadence || cycles) plan.steps[0].seconds=plan.steps[1].seconds=6;
    CHECK(wd_list_save(app.db,&plan)==S_OK);
    WdStatus status;
    wd_dispatch(&(WdCommand){.op=WD_PLAY_LIST,.asset={.id=plan.info.id}},&status);
    CHECK(SUCCEEDED(status.result) && wait_for(0,false));
    uint64_t first=picture(&s->player,true);
    CHECK((uint16_t)first==1);
    CHECK(s->active->list.media_ms[0]==10000);
    origin=first>>16;
    if (cycles) {
        // The same video returns after 8 s, but the file itself runs for
        // 10 s. A reused player still needs the origin of its new visit.
        CHECK(s->active->timer.running);
        uint64_t deadline=s->active->timer.deadline;
        int next_start=4000+8000*cycles;
        defer_until=next_start+2410;
        CHECK(cover(810,4630,1,next_start,false,false));
        const WdTimer *timer=s->early ? &s->blend.end : &s->active->timer;
        CHECK(timer->running && llabs((int64_t)timer->deadline-(int64_t)deadline-next_start)<4);
        puts("Windows: same asset, new visit after skipped cycles OK");
        result=0;
        goto done;
    }
    if (deferred) {
        // The original fade A -> B has ended. Next, miss a promotion
        // and uncover during the next fade. Finally miss a complete cycle.
        CHECK(s->active->timer.running);
        uint64_t deadline=s->active->timer.deadline;
        defer_until=10450;
        CHECK(cover(810,7220,1,6000,false,false));
        const WdTimer *timer=s->early ? &s->blend.end : &s->active->timer;
        CHECK(timer->running && llabs((int64_t)timer->deadline-(int64_t)deadline-6000)<4);
        defer_until=19320;
        CHECK(cover(11300,13230,0,12000,true,false));
        CHECK(s->blend.end.running && llabs((int64_t)s->blend.end.deadline-(int64_t)deadline-12000)<4);
        defer_until=37320;
        CHECK(cover(21200,25160,1,30000,true,false));
        CHECK(s->blend.end.running && llabs((int64_t)s->blend.end.deadline-(int64_t)deadline-30000)<4);
        puts("Windows: cold starts crossed deadlines without exposing stale frames");
        result=0;
        goto done;
    }
    if (covers) {
        // A 10 s step with a 5 s dissolve advances by 5 s. Keep one
        // independent time base across every unload, even when skipping
        // complete cycles. Compare both decoded clocks with that base.
        static const int phase[]={1340,2310,1920,2570,1470,2130,1730};
        CHECK(s->active->timer.running);
        uint64_t deadline=s->active->timer.deadline;
        int start=0,hide=810;
        for (int i=0;i<covers;i++) {
            int show=start+5000+phase[i%WD_LEN(phase)];
            int row=start/5000%2;
            printf("Return %d/%d, expected %c -> %c\n",i+1,covers,'A'+row,'B'-row);
            fflush(stdout);
            // Waiting for the same pair on the next visit would compare
            // its marker against the wrong ten-second interval.
            return_deadline=deadline+start;
            CHECK(cover(hide,show,row,start,true,false));
            CHECK(s->early && s->blend.started && s->blend.end.running);
            int64_t drift=(int64_t)s->blend.end.deadline-(int64_t)deadline-start;
            printf("  step deadline error %+lld ms\n",drift);
            CHECK(llabs(drift)<4);
            hide=(int)(wd_clock_ms()-origin)+280;
            start+=i%5==4 ? 15000 : 5000;
        }
        puts("Windows: repeated cold returns to a five-second dissolve OK");
        result=0;
        goto done;
    }
    if (cadence) {
        // Force a late callback on each prepared layer. Both real decoders
        // and the audio envelopes must start from the planned time. Delay
        // the completion callback as well, as a busy compositor would.
        static const int regular[]={3,9,17,25,33,41,5,11,23,29,39,7};
        static const int long_lag[]={89,153,222,295,352,440,113,184,257,312,380,420};
        static_assert(WD_LEN(regular)==WD_LEN(long_lag));
        const int *lag=late_test ? long_lag : regular;
        uint64_t deadline=s->active->timer.deadline;
        CHECK(s->active->timer.running);
        for (int i=0;i<(int)WD_LEN(regular);i++) {
            int row=i%2;
            uint64_t start=deadline-2000;
            int edge=(int)(start-origin);
            s->video_reserve=2000;
            until(edge-1900);
            wd_refresh();
            until(edge-180);
            // Sometimes the decoder is already ready but the controller
            // does not receive its event until after the scheduled start.
            bool postpone=late_test && i%4<2;
            if (!postpone) wd_refresh();
            WdChannel *ch=s->stage.shared;
            uint64_t checked=wd_clock_ms();
            int64_t ready=ch ? InterlockedCompareExchange64(&ch->prepared_ms,0,0) : 0;
            printf("  preparation %d, check %+lld ms, ready %+lld ms, host %ld, elapsed %llu ms, "
                   "decode %lld us, observed %d\n",i+1,(int64_t)checked-(int64_t)start,
                   ready ? ready-(int64_t)start : 0,ch ? ch->state : -1L,
                   s->stage.started ? checked-s->stage.started : 0,
                   ch ? InterlockedCompareExchange64(&ch->first_us,0,0) : 0,!!s->stage.prepared);
            CHECK(s->early && s->stage.shared && s->stage.shared->state==WD_PREPARED);
            CHECK(ready>0 && (uint64_t)ready<=start);
            CHECK(!postpone || !s->stage.prepared);
            CHECK(!s->blend.started && s->blend.end.deadline==deadline);
            if (audio) {
                WdTimings *before=metrics(&s->stage);
                CHECK(before && !sent(&s->stage) && !InterlockedCompareExchange64(&before->first_audio_ms,0,0)
                      && !InterlockedCompareExchange64(&before->endpoint_ms,0,0));
            }
            until(edge+lag[i]);
            uint64_t delayed=wd_clock_ms()-start;
            CHECK(wait_for(row,true));
            uint64_t observed=wd_clock_ms()-start;
            CHECK(s->stage.prepared==(uint64_t)ready);
            CHECK(check_picture(&s->stage,1-row,edge,true));
            uint64_t visible=picture(&s->stage,true);
            printf("  cue +%llu ms, first frame %+lld ms, observed +%llu ms, requested delay %d ms\n",
                   delayed,(int64_t)(visible>>16)-(int64_t)start,observed,lag[i]);
            until(edge+300+(late_test ? lag[i] : 0));
            wd_refresh();
            CHECK(s->early && s->stage.shared && s->blend.started);
            CHECK(check_picture(&s->stage,1-row,edge,false));
            if (audio) {
                int64_t outgoing=sent(&s->player),incoming=sent(&s->stage);
                WdTimings *sound=metrics(&s->stage);
                CHECK(sound);
                int64_t decoder=InterlockedCompareExchange64(&sound->decoder_ms,0,0);
                int64_t device=InterlockedCompareExchange64(&sound->endpoint_ms,0,0);
                int64_t pcm=InterlockedCompareExchange64(&sound->first_audio_ms,0,0);
                int64_t shown=(int64_t)(visible>>16);
                printf("  sound offsets from picture: decoder %+lld, device %+lld, PCM %+lld ms\n",
                       decoder ? decoder-shown : 0,device ? device-shown : 0,pcm ? pcm-shown : 0);
                printf("  audio %lld/%lld frames, status %ld/%#lx at %llu ms after first picture\n",
                       outgoing,incoming,s->stage.shared->sound,(DWORD)s->stage.shared->sound_error,
                       wd_clock_ms()-(visible>>16));
                if (!incoming || !outgoing) {
                    // Keep the original assertion and timestamp. Record whether
                    // a late endpoint eventually starts before tearing it down.
                    uint64_t limit=wd_clock_ms()+500;
                    while ((!sent(&s->stage) || !sent(&s->player)) && wd_clock_ms()<limit) Sleep(3);
                    int64_t opened=InterlockedCompareExchange64(&sound->endpoint_ms,0,0);
                    int64_t played=InterlockedCompareExchange64(&sound->first_audio_ms,0,0);
                    fprintf(stderr,"Late audio: device %+lld, PCM %+lld ms, %lld/%lld frames, status %ld/%#lx\n",
                            opened ? opened-shown : 0,played ? played-shown : 0,
                            sent(&s->player),sent(&s->stage),s->stage.shared->sound,
                            (DWORD)s->stage.shared->sound_error);
                }
                CHECK(incoming>0 && outgoing>0);
                CHECK(decoder && decoder<shown && device>=shown && pcm>=device);
            }
            CHECK(picture(&s->stage,false)!=visible);
            int64_t actual=InterlockedCompareExchange64(&s->stage.shared->media_origin_ms,0,0);
            int64_t intro=s->blend_at/WD_MS_100NS-(int64_t)start;
            int64_t error=actual-(int64_t)start;
            until(edge+2000+regular[(i+3)%WD_LEN(regular)]);
            CHECK(wait_for(1-row,false));
            deadline+=4000;
            const WdTimer *timer=s->early ? &s->blend.end : &s->active->timer;
            int64_t drift=(int64_t)timer->deadline-(int64_t)deadline;
            printf("  callback +%llu ms, ramp error %+lld ms, origin error %+lld ms, deadline error %+lld ms\n",
                   delayed,intro,error,drift);
            CHECK(timer->running && !drift && !intro && llabs(error)<=2);
        }
        puts("Windows: scheduled origins across 12 delayed transitions OK");
        result=0;
        goto done;
    }
    if (uncued) {
        // The next asset has never been opened by the new player. Its
        // stored duration can include AAC padding from a previous import.
        uint64_t deadline=s->active->timer.deadline;
        CHECK(!s->early && s->active->timer.running);
        CHECK(cover(780,10480,1,6000,false,false));
        int64_t period=short_loop ? 1000 : 10000;
        CHECK(s->active->list.media_ms[1]==(uint64_t)period);
        const WdTimer *timer=s->early ? &s->blend.end : &s->active->timer;
        int64_t zero=InterlockedCompareExchange64(&s->player.shared->media_origin_ms,0,0);
        int64_t error=(zero-(int64_t)deadline+4000)%period;
        if (error>period/2) error-=period;
        if (error<-period/2) error+=period;
        int64_t late=(int64_t)timer->deadline-(int64_t)deadline-6000;
        printf("Previously unopened movie: origin error %lld ms, deadline error %lld ms\n",error,late);
        CHECK(timer->running && llabs(late)<4 && llabs(error)<=40);
        result=0;
        goto done;
    }
    if (preroll) {
        // Simulate the preparation budget learned from a slow preceding
        // clip. The incoming host has decoded a frame but has never shown it.
        s->video_reserve=2400;
        until(3670);
        do {
            wd_refresh();
            if (s->stage.shared && s->stage.shared->state==WD_PREPARED) break;
            Sleep(4);
        } while (wd_clock_ms()<origin+4950);
        CHECK(s->early && !s->blend.started && s->stage.shared && s->stage.shared->state==WD_PREPARED);
        uint64_t deadline=s->blend.end.deadline;
        if (past_end) {
            CHECK(cover(5100,10580,1,6000,false,true));
            const WdTimer *timer=s->early ? &s->blend.end : &s->active->timer;
            CHECK(timer->running && llabs((int64_t)timer->deadline-(int64_t)deadline-6000)<4);
        } else {
            CHECK(cover(5040,5470,0,0,false,true));
            CHECK(s->early && !s->blend.started && !s->stage.shared->frames);
            CHECK(cover(5860,7240,0,0,true,true));
            CHECK(s->early && s->blend.started && s->blend.end.deadline==deadline);
        }
        CHECK(!reopened);
        puts("Windows: prepared layer reused without displaying its stale initial frame");
        result=0;
        goto done;
    }
    if (resident) {
        // The second layer is already playing. Resume twice in the same
        // dissolve, then come back after the outgoing movie has ended.
        until(4200);
        CHECK(wait_for(0,true));
        CHECK(s->active->list.media_ms[1]==(short_loop ? 1000 : 10000));
        uint64_t deadline=s->blend.end.deadline+6000;
        // Request the second half of a short clip so the stalled seek
        // crosses a loop boundary before either player can present.
        CHECK(cover(6510,delayed_seek && short_loop ? 7660 : 7060,0,0,true,true));
        if (!delayed_seek) CHECK(cover(8040,8530,0,0,true,true));
        CHECK(cover(9610,10580,1,6000,false,true));
        const WdTimer *timer=s->early ? &s->blend.end : &s->active->timer;
        CHECK(timer->running && !s->blend.started);
        CHECK(llabs((int64_t)timer->deadline-(int64_t)deadline)<4);
        CHECK(!reopened);
        if (delayed_seek) puts("Delayed seek: both first pictures on time, no clock reset");
        puts("Windows: both resident layers reused, successor promoted on time");
        result=0;
        goto done;
    }
    if (past_end) {
        CHECK(cover(1400,short_loop ? 7610 : 8180,0,0,true,false));
        CHECK(s->saved.id==ids[1] && !s->early && !s->blend.started);
        CHECK(!stall(360,true));
        CHECK(metrics(&s->player) && !metrics(&s->player)->stall_ms);
        result=0;
        goto done;
    }
    if (stalls) {
        until(400);
        CHECK(stall(380,false));
        CHECK(stall(610,false));
        CHECK(stall(2450,false));
        CHECK(cover(5300,short_loop ? 7610 : 8180,0,0,true,false));
        if (!s->blend.started) fprintf(stderr,"Transition ended before dual stall at %llu ms\n",
                                       (unsigned long long)(wd_clock_ms()-origin));
        CHECK(stall(360,true));
        // Keep the controller dormant so the outgoing process crosses a
        // full clip boundary. Both layers must retain their absolute PTS.
        CHECK(stall(2450,true));
        puts("Windows: measured frames after single and dual decoder stalls OK");
        result=0;
        goto done;
    }
    CHECK(cover(800,1540,0,0,false,true));
    if (short_loop) {
        // B repeats every second, but its step still lasts ten seconds.
        // A four-second transition moves the sequence forward by six.
        CHECK(cover(3000,8350,0,0,true,false));
        CHECK(s->active->list.media_ms[1]==1000);
        CHECK(cover(10250,14320,1,6000,true,false));
        CHECK(cover(16300,20400,0,12000,true,false));
        if (windows) { CHECK(wd_clock_drag()); }
        puts("Windows: short video loops inside both directions of the overlap OK");
        result=0;
        goto done;
    }
    CHECK(cover(3200,8300,0,0,true,false));
    // Deliberately leave the end-of-blend callback pending for 600 ms.
    CHECK(cover(10600,13400,1,8000,false,false));
    CHECK(cover(15100,17980,0,16000,false,false));
    // Let more than one whole cycle pass without a decoder. The first
    // layer is A once again, but its clock started at 32 s.
    CHECK(cover(19900,40700,0,32000,true,false));
    if (windows) { CHECK(wd_clock_drag()); }
    puts("Windows: first and later frames, two layers, opacity, full cycles and expired overlap OK");
    result=0;
done:
    wd_layout_cancel(S_OK);
    for (int i=0;i<app.count;i++) wd_reset_slot(&app.slots[i]);
    if (app.job) CloseHandle(app.job);
    wd_store_close(app.db);
    CoUninitialize();
    if (windows) wd_clock_close();
    return result;
}
