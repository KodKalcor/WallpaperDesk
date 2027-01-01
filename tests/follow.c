#include "control.h"
#include <stdio.h>
#include <stdlib.h>

// Two real playback hosts, isolated controller and simulated visibility.
// The real-time and repeated modes do not inject time. Neither the system
// clock nor desktop is changed, even in the accelerated long-gap tests.
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"follow:%d %s (error %lx)\n", \
    __LINE__,#x,(DWORD)s->error); goto done; } } while (0)
static Slot *const s=&app.slots[0];

static int64_t import(const WCHAR *path)
{
    WdSource *source=calloc(1,sizeof(*source));
    WdPoster *poster=calloc(1,sizeof(*poster));
    bool ok=source && poster && GetFullPathNameW(path,WD_PATH,source->path,nullptr) &&
        wd_probe_source(app.job,source,poster,nullptr)==S_OK &&
        wd_store_add(app.db,source,poster,0)==S_OK;
    int64_t id=ok ? source->id : 0;
    free(source);
    free(poster);
    return id;
}

static bool command(WdCommand c)
{
    WdStatus status;
    wd_dispatch(&c,&status);
    return SUCCEEDED(status.result);
}

static bool wait_for(int64_t id,bool fading)
{
    uint64_t limit=GetTickCount64()+9000;
    do {
        wd_refresh();
        if (s->saved.id==id && !s->catching_up && !app.change && s->player.shared &&
            s->player.shared->state==WD_PLAYING &&
            (fading ? s->early && s->blend.started && s->stage.shared &&
                      s->stage.shared->state==WD_PLAYING && s->stage.shared->opacity>0 :
                      !s->pending || (s->early && !s->blend.started))) return true;
        HANDLE signal=s->stage.process ? s->stage.status : s->player.status;
        if (signal && !fading) WaitForSingleObject(signal,12);
        else Sleep(5);
    } while (GetTickCount64()<limit);
    fprintf(stderr,"Expected id %lld fade %d, got %lld, pending %d, stage %d, gap %llu\n",
            id,fading,s->saved.id,s->pending,!!s->stage.process,(unsigned long long)s->hidden.elapsed);
    return false;
}

static void hide(bool covered)
{
    app.covered[0]=app.covered[1]=covered;
    wd_refresh();
}

static int64_t first(WdChild *p)
{
    return p->shared ? InterlockedCompareExchange64(&p->shared->first_position,0,0)/WD_MS_100NS : -1;
}

static int64_t first_shown(WdChild *p)
{
    if (!p->shared || p->shared->mode!=WD_MODE_TEST) return -1;
    WdTimings *t=(WdTimings *)(p->shared+1);
    return InterlockedCompareExchange64(&t->first_shown_ms,0,0);
}

static int64_t position(WdChild *p)
{
    return p->shared ? InterlockedCompareExchange64(&p->shared->position,0,0)/WD_MS_100NS : -1;
}

static uint64_t absence(uint64_t ms)
{
    s->hidden.elapsed=ms;
    return s->hidden.since=wd_clock_ms();
}

static bool aligned(WdChild *p,int64_t target,uint64_t revealed)
{
    int64_t elapsed=(int64_t)(wd_clock_ms()-revealed);
    int64_t current=position(p);
    printf("At reveal %lld ms + setup %lld ms, first %lld ms, visible %lld ms\n",
           target,elapsed,first(p),current);
    return first(p)>=target-90 && first(p)<=target+elapsed+90 && llabs(current-target-elapsed)<110;
}

static int compare(const void *a,const void *b)
{
    int64_t x=*(const int64_t *)a,y=*(const int64_t *)b;
    return (x>y)-(x<y);
}

static bool seek_latency(int64_t id,unsigned rounds)
{
    int64_t samples[1000],worst=0;
    unsigned kept=0;
    for (unsigned i=0;i<rounds;i++) {
        DWORD old=GetProcessId(s->player.process);
        hide(true);
        uint64_t deadline=GetTickCount64()+2000;
        while (s->player.shared && s->player.shared->state!=WD_FROZEN && GetTickCount64()<deadline)
            WaitForSingleObject(s->player.status,10);
        if (!s->player.shared || s->player.shared->state!=WD_FROZEN || !s->hidden.running ||
            s->hidden_length<200) return false;
        Sleep(40);
        // Use the entire clip, including non-keyframes and loop boundaries.
        uint64_t length=s->hidden_length,wanted=(73+1637u*i)%(length-90);
        s->hidden.elapsed=s->hidden_length*2+wanted-(s->hidden_position%s->hidden_length);
        uint64_t revealed=s->hidden.since=wd_clock_ms();
        int64_t begin=wd_clock();
        hide(false);
        if (!wait_for(id,false)) return false;
        samples[i]=(wd_clock()-begin)/10;
        if (GetProcessId(s->player.process)==old) kept++;
        int64_t position=first(&s->player);
        // The playhead advances during the seek. Compare the first
        // presented frame to its actual presentation time, including wraps.
        uint64_t shown=(uint64_t)first_shown(&s->player);
        if (shown<revealed || shown>wd_clock_ms() || position<0 || (uint64_t)position>=length)
            return false;
        int64_t target=(int64_t)((wanted+shown-revealed)%length);
        int64_t error=llabs(position-target);
        if ((uint64_t)error>length/2) error=(int64_t)length-error;
        if (error>90) {
            fprintf(stderr,"seek %u at %llu + %llu ms, expected %lld got %lld\n",i,
                    (unsigned long long)wanted,(unsigned long long)(shown-revealed),target,position);
            return false;
        }
        if (error>worst) worst=error;
        Sleep(42+i%23);
    }
    qsort(samples,rounds,sizeof(samples[0]),compare);
    printf("Resume x%u reused %u, p50 %.2f ms p95 %.2f ms max %.2f ms, worst seek error %lld ms\n",
           rounds,kept,samples[(rounds-1)/2]/1000.,samples[(rounds*95-1)/100]/1000.,
           samples[rounds-1]/1000.,worst);
    return kept==rounds;
}

// Exercise the user's timeline with actual elapsed time and two real
// decoders. Only the two monitors' visibility flags are simulated. Do not
// write to the hidden clock or accelerate the transition.
static bool elapsed_return(int64_t a,int64_t b)
{
    bool ok=false;
    app.prefs.unload_seconds=0;
    HANDLE resident=s->player.process;
    hide(true);
    CHECK(s->hidden.running && s->hidden_left>10000);
    uint64_t before=GetTickCount64(),origin=s->hidden_position;
    Sleep(2000);
    uint64_t gap=GetTickCount64()-before;
    hide(false);
    CHECK(wait_for(a,false));
    CHECK(resident==s->player.process && llabs(first(&s->player)-(int64_t)(origin+gap))<95);
    printf("Real gap %llu ms, same decoder, wanted %llu got %lld ms\n",
           (unsigned long long)gap,(unsigned long long)(origin+gap),first(&s->player));

    app.prefs.unload_seconds=1;
    for (unsigned i=0;i<2;i++) {
        hide(true);
        CHECK(s->hidden.running && s->hidden_left>(i ? 0u : 4400u));
        uint64_t left=s->hidden_left;
        uint64_t when=s->hidden.since+(i ? left+1200 : left-2500);
        Sleep(1150);
        wd_refresh();
        CHECK(!s->player.process && !s->stage.process && s->hidden.running);
        uint64_t now=wd_clock_ms();
        if (now<when) Sleep((DWORD)(when-now));
        int64_t late=(int64_t)wd_clock_ms()-(int64_t)when;
        hide(false);
        HANDLE companion=s->companion.process;
        if (!i) CHECK(companion && s->stage.process && !s->player.process);
        CHECK(wait_for(i ? b : a,!i));
        if (!i) CHECK(!s->companion.process && s->stage.process==companion);
        int64_t seen=(int64_t)(wd_clock_ms()-when);
        int64_t main_frame=position(&s->player);
        int64_t overlay=i ? 0 : position(&s->stage);
        int64_t left_error=(int64_t)wd_timer_left(s->early ? &s->blend.end : &s->active->timer,wd_clock_ms())
            - (i ? 5800 : 2500) + seen;
        printf("After load %lld ms, current frame %lld (error %lld), incoming %lld (error %lld), deadline error %lld ms\n",
               seen-late,main_frame,main_frame-(i ? 6200 : 9500)-seen,overlay,
               i ? 0 : overlay-2500-seen,left_error);
        if (!i) {
            printf("Real return during fade %lld + %lld ms, opacity %ld/255\n",
                   first(&s->player),first(&s->stage),s->stage.shared->opacity);
            CHECK(llabs(main_frame-9500-seen)<110 && llabs(overlay-2500-seen)<110);
            CHECK(llabs(s->stage.shared->opacity-(2500+seen)*255/5000)<9);
        } else {
            printf("Real return after boundary %lld ms, group on clip B\n",first(&s->player));
            CHECK(llabs(main_frame-6200-seen)<110 && wd_current(&s->active->sequence)==1);
            CHECK(wd_list_playing(app.db,app.displays[1].key).position==1);
        }
        CHECK(llabs(left_error)<25);
    }
    ok=true;
done:
    return ok;
}

static int64_t circular_error(int64_t value,int64_t reference,int64_t period)
{
    int64_t diff=(value-reference)%period;
    return diff>period/2 ? diff-period : diff<-period/2 ? diff+period : diff;
}

// Window drags can generate a burst of automatic holds shorter than one
// video frame. Verify both the actual host's media clock and the controller
// deadline. Neither is allowed to lose one small interval per event.
static bool brief_return(int64_t id,unsigned rounds)
{
    bool ok=false;
    app.prefs.unload_seconds=0;
    HANDLE resident=s->player.process;
    WdChannel *ch=s->player.shared;
    int64_t period=ch->source.duration/WD_MS_100NS;
    CHECK(period>400 && s->active && s->active->timer.running);
    uint64_t end=s->active->timer.deadline;
    int64_t anchor=InterlockedCompareExchange64(&ch->media_origin_ms,0,0);
    int64_t worst=0,drift=0,hidden=0,peak=0;
    unsigned brief=0;
    for (unsigned i=0;i<rounds;i++) {
        Sleep(52+(i*29)%50);
        hide(true);
        CHECK(s->hidden.running);
        uint64_t tick=s->hidden.since;
        Sleep(9+(i*7)%11);
        uint64_t gap=wd_clock_ms()-tick;
        if (gap<1000u/(unsigned)wd_limit(app.prefs)) brief++;
        hidden+=(int64_t)gap;
        hide(false);
        CHECK(wait_for(id,false) && s->player.process==resident && s->active && s->active->timer.running);
        int64_t actual=InterlockedCompareExchange64(&ch->media_origin_ms,0,0);
        drift=circular_error(actual,anchor,period);
        if (llabs(drift)>peak) peak=llabs(drift);
        int64_t delta=(int64_t)s->active->timer.deadline-(int64_t)end;
        if (llabs(delta)>worst) worst=llabs(delta);
    }
    Sleep(130);
    int64_t frame_error=circular_error(position(&s->player),(int64_t)wd_clock_ms()-anchor,period);
    printf("Short covers %u of %u, hidden %lld ms, origin drift %lld (peak %lld), deadline peak %lld, frame error %lld ms\n",
           brief,rounds,hidden,drift,peak,worst,frame_error);
    CHECK(brief && peak<=25 && worst<=5 && llabs(frame_error)<120);
    // A very short automatic hold followed by a manual pause must keep
    // only the automatic time. The manual interval is deliberately longer
    // than one frame but shorter than the unload delay.
    hide(true);
    Sleep(12);
    CHECK(command((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE}));
    uint64_t paused_at=wd_clock_ms();
    hide(false);
    Sleep(360);
    CHECK(ch->state==WD_FROZEN && !s->hidden.running);
    int64_t frozen=position(&s->player);
    Sleep(140);
    CHECK(position(&s->player)==frozen);
    int64_t held=(int64_t)(wd_clock_ms()-paused_at);
    CHECK(command((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO}));
    CHECK(wait_for(id,false) && s->active && s->active->timer.running);
    int64_t manual=(int64_t)s->active->timer.deadline-(int64_t)end;
    Sleep(120);
    frame_error=circular_error(position(&s->player),(int64_t)wd_clock_ms()-anchor-held,period);
    printf("Manual hold after a short cover: %lld ms held, deadline +%lld, frame error %lld ms\n",
           held,manual,frame_error);
    CHECK(llabs(held-manual)<55 && llabs(frame_error)<120);
    ok=true;
done:
    return ok;
}

static bool repeated_return(int64_t id,unsigned rounds)
{
    bool ok=false;
    app.prefs.unload_seconds=0;
    HANDLE resident=s->player.process;
    WdChannel *ch=s->player.shared;
    int64_t period=ch->source.duration/WD_MS_100NS;
    CHECK(period>400 && ch->source.fps1000>0);
    int64_t initial=first(&s->player),start=first_shown(&s->player);
    CHECK(start>0 && initial>=0 && initial<period);
    int64_t frame=1000000/ch->source.fps1000+1;
    uint64_t deadline=s->active ? s->active->timer.deadline : 0;
    int64_t anchor=start-initial,waiting=0,peak=0,late=0,error=0,worst=0,setup_ms[1000];
    CHECK(rounds && rounds<=WD_LEN(setup_ms));
    for (unsigned i=0;i<rounds;i++) {
        Sleep(112+(i*29)%110);
        hide(true);
        Sleep(157+(i*43)%137);
        CHECK(s->player.process==resident && s->hidden.running && ch->state==WD_FROZEN);
        int64_t opened=wd_clock();
        hide(false);
        CHECK(wait_for(id,false) && s->player.process==resident);
        int64_t restored=wd_clock();
        int64_t shown=first_shown(&s->player),pts=first(&s->player);
        CHECK(shown>=opened/WD_MS_100NS && shown<=restored/WD_MS_100NS && pts>=0 && pts<period);
        // Compare every presentation to a single origin. The playhead
        // continues while the decoder is seeking, including across loops.
        // A slow observer must not change the expected frame either.
        int64_t setup=setup_ms[i]=shown-opened/WD_MS_100NS;
        error=circular_error(pts,shown-anchor,period);
        if (llabs(error)>frame+50 || setup>frame+50)
            printf("  return %u after %lld ms, first %lld ms, expected %lld ms at output, error %+lld ms\n",
                   i+1,setup,pts,(shown-anchor)%period,error);
        if (deadline) {
            CHECK(s->active && s->active->timer.running);
            late=(int64_t)s->active->timer.deadline-(int64_t)deadline;
            if (llabs(late)>worst) worst=llabs(late);
        }
        if (llabs(error)>peak) peak=llabs(error);
        waiting+=restored-opened;
        if ((i+1)%10==0 || i+1==rounds)
            printf("Real resume %u, wall error %lld ms (peak %lld), deadline error %lld ms (peak %lld), waits %.1f ms\n",
                   i+1,error,peak,late,worst,(double)waiting/WD_MS_100NS);
    }
    qsort(setup_ms,rounds,sizeof(*setup_ms),compare);
    printf("Wait for first output p50 %lld p95 %lld p99 %lld max %lld ms, frame error limit %lld ms\n",
           setup_ms[(rounds-1)/2],setup_ms[(rounds*95-1)/100],setup_ms[(rounds*99-1)/100],
           setup_ms[rounds-1],frame+50);
    CHECK(peak<=frame+50 && worst<=5);
    ok=true;
done:
    return ok;
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    if (argc<4 || argc>7 || !GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0) ||
        FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 2;
    int result=1;
    app.headless=true;
    app.count=app.total=wd_outputs(app.displays);
    CHECK(app.count==2);
    app.topology=1;
    for (int i=0;i<2;i++) app.links[i]=(Link){.owner=i,.members=1u<<i};
    app.prefs=wd_defaults();
    app.prefs.unload_seconds=1;
    bool brief=argc>=4 && !wcscmp(argv[1],L"--brief");
    bool timed=brief || (argc>=4 && !wcscmp(argv[1],L"--repeat-list"));
    bool repeat=timed || (argc>=4 && !wcscmp(argv[1],L"--repeat"));
    bool benchmark=repeat || (argc==4 && !wcscmp(argv[1],L"--measure"));
    bool audio=false,realtime=false;
    for (int i=benchmark ? 4 : 5;i<argc;i++) {
        if (!wcscmp(argv[i],L"--silent-track")) audio=true;
        else if (!wcscmp(argv[i],L"--realtime")) realtime=true;
        else goto done;
    }
    if (audio) { app.prefs.sound=true; app.prefs.volume=50; }
    app.db=wd_store_open();
    app.job=wd_job();
    CHECK(app.db && app.job && app.prefs.sync_hidden);
    int64_t a=import(argv[benchmark ? 2 : 1]);
    CHECK(a);
    if (timed) {
        WdPlaylist plan={.info={.name=L"Частые скрытия",.count=2,.mode=WD_LOOP},
            .steps={{a,1800,0,WD_COVER},{a,60,0,WD_CONTAIN}}};
        CHECK(wd_list_save(app.db,&plan)==S_OK);
        CHECK(command((WdCommand){.op=WD_GROUP,.members=3,.layout=WD_SPAN,.list=true,.asset={.id=plan.info.id}}));
    } else CHECK(command((WdCommand){.op=WD_GROUP,.members=3,.layout=WD_SPAN,.asset={.id=a}}));
    CHECK(wait_for(a,false));
    if (timed) {
        wd_refresh(); // A just-committed group is armed on the next event.
        CHECK(s->active && s->active->timer.running);
    }
    if (argc>=5 || benchmark) {
        unsigned long rounds=wcstoul(argv[benchmark ? 3 : 4],nullptr,10);
        CHECK(rounds<=1000);
        if (rounds) CHECK(brief ? brief_return(a,(unsigned)rounds) :
                          repeat ? repeated_return(a,(unsigned)rounds) : seek_latency(a,(unsigned)rounds));
        if (benchmark) { CHECK(rounds); result=0; goto done; }
    }
    HANDLE original=s->player.process;
    app.covered[0]=true;
    wd_refresh();
    Sleep(180);
    CHECK(!s->hidden.running && s->player.process==original);
    hide(true);
    CHECK(s->hidden.running && s->hidden_length>11000);
    uint64_t origin=s->hidden_position;
    uint64_t covered_at=s->hidden.since;
    Sleep(400);
    CHECK(s->player.shared && s->player.shared->state==WD_FROZEN);
    int64_t frozen=s->player.shared->frames;
    int64_t quiet=s->player.shared->audio_frames;
    Sleep(250);
    CHECK(frozen==s->player.shared->frames);
    if (audio) CHECK(quiet==s->player.shared->audio_frames);
    int64_t hidden_ms=(int64_t)(wd_clock_ms()-covered_at);
    hide(false);
    CHECK(wait_for(a,false));
    int64_t delta=first(&s->player)-(int64_t)origin;
    if (delta<0) delta+=(int64_t)s->hidden_length;
    printf("Single video catch-up %lld ms after %lld ms, other output kept the group moving\n",delta,hidden_ms);
    CHECK(hidden_ms>=600 && llabs(delta-hidden_ms)<80 && original==s->player.process);
    if (audio) {
        uint64_t deadline=GetTickCount64()+3000;
        while (s->player.shared->audio_frames<=quiet && GetTickCount64()<deadline) Sleep(10);
        CHECK(s->player.shared->audio_frames>quiet && s->player.shared->sound==WD_SOUND_PLAYING);
        puts("Silent AAC output paused and resumed with the existing video host");
    }
    CHECK(command((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE}));
    hide(true);
    Sleep(400);
    hide(false);
    CHECK(!s->hidden.running && !s->catching_up && s->player.shared->state==WD_FROZEN);
    CHECK(command((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO}) && wait_for(a,false));
    int64_t b=import(argv[2]),still=import(argv[3]);
    CHECK(b && still);
    WdPlaylist list={.info={.name=L"Синхронизация",.count=3,.mode=WD_LOOP},
        .steps={{a,0,0,WD_COVER},{b,0,0,WD_COVER},{still,6,0,WD_COVER}}};
    CHECK(wd_list_save(app.db,&list)==S_OK);
    CHECK(command((WdCommand){.op=WD_PLAY_LIST,.asset={.id=list.info.id}}) && wait_for(a,false));
    CHECK(s->active && s->active->list.media_ms[0]==12000 && s->active->list.media_ms[1]==12000);
    if (realtime) {
        CHECK(elapsed_return(a,b));
        result=0;
        goto done;
    }
    hide(true);
    Sleep(1100);
    wd_refresh();
    CHECK(!s->player.process && !s->stage.process && s->hidden.running);
    // Reappear 1.2 s after the end of clip A. Five seconds of B have
    // already played in the dissolve, so the first frame should be at 6.2 s.
    uint64_t revealed=absence(s->hidden_left+1200);
    hide(false);
    CHECK(wait_for(b,false));
    CHECK(aligned(&s->player,6200,revealed) && wd_current(&s->active->sequence)==1);
    CHECK(wd_list_playing(app.db,app.displays[1].key).position==1);
    printf("Unloaded during A, restored B at %lld ms after its intro\n",first(&s->player));
    hide(true);
    CHECK(s->hidden_left>3100);
    // Cross B and the photo, then jump back to the middle of A -> B.
    // The full repeated period is 12+12+6 - (5+3+3) = 19 seconds.
    revealed=absence(s->hidden_left+3000+6500+19000ULL*1234);
    hide(false);
    CHECK(wait_for(a,true));
    printf("Mid-transition restore %lld + %lld ms, opacity %ld/255\n",
           first(&s->player),first(&s->stage),s->stage.shared->opacity);
    CHECK(aligned(&s->player,9500,revealed) && aligned(&s->stage,2500,revealed));
    CHECK(llabs(s->stage.shared->opacity-(2500+(int64_t)(wd_clock_ms()-revealed))*255/5000)<9);
    // The two clocks, the opacity envelope and the playlist deadline all
    // advance together through brief automatic holds in the overlap.
    uint64_t end_at=s->blend.end.deadline;
    HANDLE under=s->player.process,over=s->stage.process;
    unsigned bursts=0;
    for (unsigned i=0;i<8 && end_at>wd_clock_ms()+650;i++) {
        Sleep(47);
        hide(true);
        uint64_t tick=s->hidden.since;
        Sleep(11);
        hide(false);
        if (wd_clock_ms()-tick>=1000u/(unsigned)wd_limit(app.prefs)) break;
        CHECK(wait_for(a,true) && s->player.process==under && s->stage.process==over);
        CHECK(s->blend.end.deadline==end_at);
        bursts++;
    }
    CHECK(wait_for(a,true));
    int64_t elapsed=(int64_t)(wd_clock_ms()-revealed);
    printf("Short covers in fade %u, deadline error %lld ms\n",bursts,(int64_t)s->blend.end.deadline-(int64_t)end_at);
    CHECK(llabs(position(&s->player)-9500-elapsed)<110 && llabs(position(&s->stage)-2500-elapsed)<110);
    CHECK(llabs(s->stage.shared->opacity-(2500+elapsed)*255/5000)<12);
    hide(true);
    Sleep(220);
    CHECK(s->hidden.running);
    int64_t expected=5000+3000-(int64_t)s->hidden_left;
    revealed=absence(3000);
    hide(false);
    CHECK(wait_for(b,false));
    CHECK(aligned(&s->player,expected,revealed));
    // Crossing several entries never starts those intermediate decoders.
    hide(true);
    revealed=absence(s->hidden_left+1000);
    hide(false);
    CHECK(wait_for(still,true));
    CHECK(s->stage.shared->source.id==a && aligned(&s->stage,1000,revealed));
    CHECK(command((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE}));
    Sleep(120);
    LONG opacity=s->stage.shared->opacity;
    Sleep(320);
    CHECK(s->stage.shared->opacity==opacity && !s->hidden.running);
    CHECK(command((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO}));
    CHECK(wait_for(a,false));
    // At reveal only five milliseconds of A remain. Opening its decoder
    // must not postpone B, replay A from the start or restart the fade.
    hide(true);
    Sleep(1100);
    wd_refresh();
    CHECK(!s->player.process && s->hidden.running && s->hidden_left>1000);
    revealed=absence(s->hidden_left-5);
    hide(false);
    CHECK(s->companion.process && !s->player.process && !s->stage.process);
    CHECK(s->queued && s->blend_wake==s->queued->timer.deadline && s->blend_wake==revealed+5);
    CHECK(s->companion.shared->source.id==b && s->companion.shared->volume==0);
    HANDLE successor=s->companion.process;
    Sleep(85);
    wd_refresh();
    CHECK(!s->companion.process && (s->stage.process==successor || s->player.process==successor));
    CHECK(!s->player.shared || s->player.shared->source.id==b);
    CHECK(wait_for(b,false));
    CHECK(s->player.process==successor);
    CHECK(aligned(&s->player,4995,revealed));
    CHECK(wd_current(&s->active->sequence)==1);
    const WdTimer *end=s->early ? &s->blend.end : &s->active->timer;
    printf("Expired overlap deadline error %lld ms\n",(int64_t)end->deadline-(int64_t)revealed-7005);
    CHECK(end->running && llabs((int64_t)end->deadline-(int64_t)revealed-7005)<25);
    puts("Long gaps, two moving layers, photo, manual hold and group cursor OK");
    result=0;
done:
    wd_layout_cancel(S_OK);
    for (int i=0;i<app.count;i++) wd_reset_slot(&app.slots[i]);
    if (app.job) CloseHandle(app.job);
    wd_store_close(app.db);
    CoUninitialize();
    return result;
}
