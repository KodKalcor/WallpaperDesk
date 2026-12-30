#include "control.h"
#include <stdio.h>
#include <stdlib.h>

// Two real playback hosts, isolated controller and simulated visibility.
// Only the long gaps are injected. Neither desktop nor system time changes.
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
        uint64_t wanted=(73+1637u*i)%(s->hidden_length-90);
        s->hidden.elapsed=s->hidden_length*2+wanted-(s->hidden_position%s->hidden_length);
        s->hidden.since=GetTickCount64();
        int64_t begin=wd_clock();
        hide(false);
        if (!wait_for(id,false)) return false;
        samples[i]=(wd_clock()-begin)/10;
        if (GetProcessId(s->player.process)==old) kept++;
        int64_t position=first(&s->player);
        int64_t error=llabs(position-(int64_t)wanted);
        if (error>90) {
            fprintf(stderr,"seek %u wanted %llu got %lld\n",i,(unsigned long long)wanted,position);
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

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    if ((argc!=4 && argc!=5 && argc!=6) || !GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0) ||
        FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 2;
    int result=1;
    app.headless=true;
    app.count=app.total=wd_outputs(app.displays);
    CHECK(app.count==2);
    app.topology=1;
    for (int i=0;i<2;i++) app.links[i]=(Link){.owner=i,.members=1u<<i};
    app.prefs=wd_defaults();
    app.prefs.unload_seconds=1;
    bool benchmark=argc==4 && !wcscmp(argv[1],L"--measure");
    bool audio=argc==6 && !wcscmp(argv[5],L"--silent-track");
    if (audio) { app.prefs.sound=true; app.prefs.volume=50; }
    app.db=wd_store_open();
    app.job=wd_job();
    CHECK(app.db && app.job && app.prefs.sync_hidden);
    int64_t a=import(argv[benchmark ? 2 : 1]);
    CHECK(a);
    CHECK(command((WdCommand){.op=WD_GROUP,.members=3,.layout=WD_SPAN,.asset={.id=a}}));
    CHECK(wait_for(a,false));
    if (argc>=5 || benchmark) {
        unsigned long rounds=wcstoul(argv[benchmark ? 3 : 4],nullptr,10);
        CHECK(rounds<=1000);
        if (rounds) CHECK(seek_latency(a,(unsigned)rounds));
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
    Sleep(400);
    CHECK(s->player.shared && s->player.shared->state==WD_FROZEN);
    int64_t frozen=s->player.shared->frames;
    int64_t quiet=s->player.shared->audio_frames;
    Sleep(250);
    CHECK(frozen==s->player.shared->frames);
    if (audio) CHECK(quiet==s->player.shared->audio_frames);
    hide(false);
    CHECK(wait_for(a,false));
    int64_t delta=first(&s->player)-(int64_t)origin;
    if (delta<0) delta+=(int64_t)s->hidden_length;
    CHECK(delta>=600 && delta<=850 && original==s->player.process);
    if (audio) {
        uint64_t deadline=GetTickCount64()+3000;
        while (s->player.shared->audio_frames<=quiet && GetTickCount64()<deadline) Sleep(10);
        CHECK(s->player.shared->audio_frames>quiet && s->player.shared->sound==WD_SOUND_PLAYING);
        puts("Silent AAC output paused and resumed with the existing video host");
    }
    printf("Single video catch-up %lld ms, other output kept the group moving\n",delta);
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
    hide(true);
    Sleep(1100);
    wd_refresh();
    CHECK(!s->player.process && !s->stage.process && s->hidden.running);
    // Reappear 1.2 s after the end of clip A. Five seconds of B have
    // already played in the dissolve, so the first frame should be at 6.2 s.
    s->hidden.elapsed=s->hidden_left+1200;
    s->hidden.since=GetTickCount64();
    hide(false);
    CHECK(wait_for(b,false));
    CHECK(llabs(first(&s->player)-6200)<90 && wd_current(&s->active->sequence)==1);
    CHECK(wd_list_playing(app.db,app.displays[1].key).position==1);
    printf("Unloaded during A, restored B at %lld ms after its intro\n",first(&s->player));
    hide(true);
    CHECK(s->hidden_left>3100);
    // Cross B and the photo, then jump back to the middle of A -> B.
    // The full repeated period is 12+12+6 - (5+3+3) = 19 seconds.
    s->hidden.elapsed=s->hidden_left+3000+6500+19000ULL*1234;
    s->hidden.since=GetTickCount64();
    hide(false);
    CHECK(wait_for(a,true));
    printf("Mid-transition restore %lld + %lld ms, opacity %ld/255\n",
           first(&s->player),first(&s->stage),s->stage.shared->opacity);
    CHECK(llabs(first(&s->player)-9500)<90 && llabs(first(&s->stage)-2500)<90);
    CHECK(s->stage.shared->opacity>=118 && s->stage.shared->opacity<165);
    hide(true);
    Sleep(220);
    CHECK(s->hidden.running);
    s->hidden.elapsed=3000;
    s->hidden.since=GetTickCount64();
    hide(false);
    CHECK(wait_for(b,false));
    CHECK(first(&s->player)>=5440 && first(&s->player)<5900);
    // Crossing several entries never starts those intermediate decoders.
    hide(true);
    s->hidden.elapsed=s->hidden_left+1000;
    s->hidden.since=GetTickCount64();
    hide(false);
    CHECK(wait_for(still,true));
    CHECK(s->stage.shared->source.id==a && llabs(first(&s->stage)-1000)<90);
    CHECK(command((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE}));
    Sleep(120);
    LONG opacity=s->stage.shared->opacity;
    Sleep(320);
    CHECK(s->stage.shared->opacity==opacity && !s->hidden.running);
    CHECK(command((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO}));
    CHECK(wait_for(a,false));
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
