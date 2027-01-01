#include "ipc.h"
#include "child.h"
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>

// Long-running stability measurements belong in a separate executable. The
// production controller has no sampler and no logging timer.
#define CHECK(e) do { if (!(e)) { fprintf(stderr,"soak:%d %s (last error %lu)\n", \
    __LINE__,#e,GetLastError()); goto cleanup; } } while (0)

typedef struct {
    uint64_t memory;
    DWORD handles,gdi,user;
} Usage;

typedef struct {
    double *values;
    size_t count;
} Times;

static WdStatus state;
static HANDLE controller,job;
static HRESULT last_reply;
static unsigned shutdown_overruns;
static int expected_outputs=1;

static bool request(WdCommand c)
{
    last_reply=wd_call(c,&state);
    return SUCCEEDED(last_reply) && state.pid==GetProcessId(controller);
}

static bool wait_for(int64_t id)
{
    uint64_t start=GetTickCount64();
    do {
        if (request((WdCommand){})) {
            WdScreen *panel=&state.screen[0];
            if (FAILED(panel->error) || state.count!=expected_outputs) return false;
            if (panel->asset.id==id && !panel->pending && !state.switching &&
                (id ? panel->pid && panel->frames>0 && panel->reason==WD_OK : !panel->pid)) return true;
        }
        if (WaitForSingleObject(controller,8)!=WAIT_TIMEOUT) return false;
    } while (GetTickCount64()-start<8000);
    return false;
}

static bool usage(Usage *s)
{
    PROCESS_MEMORY_COUNTERS_EX pm={.cb=sizeof(pm)};
    if (!GetProcessMemoryInfo(controller,(PROCESS_MEMORY_COUNTERS *)&pm,sizeof(pm)) ||
        !GetProcessHandleCount(controller,&s->handles)) return false;
    s->memory=pm.PrivateUsage;
    s->gdi=GetGuiResources(controller,GR_GDIOBJECTS);
    s->user=GetGuiResources(controller,GR_USEROBJECTS);
    return true;
}

static bool quiet(void)
{
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info;
    if (!QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&info,sizeof(info),nullptr)) return false;
    return info.ActiveProcesses==1;
}

// Inspect only this harness's private job. A burst can leave an older
// renderer draining even when the last assigned one exited promptly.
static void trace_members(int64_t start,DWORD player)
{
    union {
        JOBOBJECT_BASIC_PROCESS_ID_LIST list;
        unsigned char space[sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST)+32*sizeof(ULONG_PTR)];
    } members={};
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info={};
    if (!QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&info,sizeof(info),nullptr) ||
        !QueryInformationJobObject(job,JobObjectBasicProcessIdList,&members,sizeof(members),nullptr)) return;
    fprintf(stderr,"%.1f ms, %lu active processes:",(wd_clock()-start)/10000.,info.ActiveProcesses);
    for (DWORD k=0;k<members.list.NumberOfProcessIdsInList;k++) {
        DWORD id=(DWORD)members.list.ProcessIdList[k];
        const char *role=id==GetProcessId(controller) ? "controller" : id==player ? "last" : "other";
        fprintf(stderr," %s=%lu",role,id);
    }
    fputc('\n',stderr);
}

static bool trace_failure(const char *phase,int iteration,int64_t started,DWORD player)
{
    DWORD code=0;
    GetExitCodeProcess(controller,&code);
    fprintf(stderr,"checkpoint %d failed at %s, %.1f ms, reply %08lx, controller %lu (%lu), "
            "previous player %lu, now %lu, error %08lx, reason %u\n", iteration,phase,
            (wd_clock()-started)/10000.,(DWORD)last_reply,GetProcessId(controller),code,
            player,state.screen[0].pid,(DWORD)state.screen[0].error,state.screen[0].reason);
    for (unsigned attempt=0;attempt<2;attempt++) {
        trace_members(started,player);
        if (!attempt) WaitForSingleObject(controller,1500);
    }
    return false;
}

static bool unload(Times *times,Usage *sample,int iteration,uint64_t epoch)
{
    DWORD player=state.screen[0].pid;
    int64_t start=wd_clock();
    if (!request((WdCommand){.op=WD_GLOBAL,.manual=WD_UNLOAD}))
        return trace_failure("unload request",iteration,start,player);
    if (state.screen[0].pid) return trace_failure("player retained",iteration,start,player);
    int64_t reply=wd_clock(),previous=reply,gap=0;
    const int checkpoints[]={500,1300,2000,5000,10000};
    unsigned next=0;
    while (!quiet()) {
        int64_t now=wd_clock();
        if (now-previous>gap) gap=now-previous;
        previous=now;
        if (now-start>15*WD_SECOND) return trace_failure("job exit",iteration,start,player);
        if (next<WD_LEN(checkpoints) && now-start>=checkpoints[next]*WD_MS_100NS) {
            trace_members(start,player);
            do ++next; while (next<WD_LEN(checkpoints) && now-start>=checkpoints[next]*WD_MS_100NS);
        }
        Sleep(5);
    }
    int64_t end=wd_clock();
    if (end-previous>gap) gap=end-previous;
    double latency=(end-start)/10000.;
    times->values[times->count++]=latency;
    // Keep measuring through individual slow exits. The 2-second bound
    // is still enforced on every checkpoint, including the final one.
    if (latency>2000.) {
        shutdown_overruns++;
        fprintf(stderr,"Slow process exit at %d: %.1f ms, reply %.1f ms, retired pid %lu, "
                "longest observer gap %.1f ms\n",iteration,latency,(reply-start)/10000.,player,gap/10000.);
    }
    // Allow the controller's process-wait worker to release its final handle.
    Sleep(180);
    if (!usage(sample)) return trace_failure("process counters",iteration,start,player);
    if (!quiet()) return trace_failure("process restarted",iteration,start,player);
    printf("checkpoint %d elapsed %.1f s unload %.1f ms private %.3f MiB handles %lu GDI %lu USER %lu reply %.1f ms\n",
           iteration,(GetTickCount64()-epoch)/1000.,latency,sample->memory/1048576.,
           sample->handles,sample->gdi,sample->user,(reply-start)/10000.);
    fflush(stdout);
    if (!request((WdCommand){.op=WD_CLEAR}) || !wait_for(0))
        return trace_failure("clear assignment",iteration,start,player);
    return request((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO}) ||
           trace_failure("automatic mode",iteration,start,player);
}

static int order(const void *x,const void *y)
{
    double a=*(const double *)x,b=*(const double *)y;
    return (a>b)-(a<b);
}

static bool observe_idle(int seconds)
{
    FILETIME a,b,user,kernel;
    IO_COUNTERS first,last;
    Usage baseline={},memory={};
    ULONG64 cycles_before=0,cycles_after=0;
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION initial,final;
    if (!request((WdCommand){.op=WD_GLOBAL,.manual=WD_UNLOAD})) return false;
    Sleep(2000);
    if (!QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&initial,sizeof(initial),nullptr) ||
        initial.ActiveProcesses!=1 || !usage(&baseline) ||
        !GetProcessTimes(controller,&a,&b,&kernel,&user) ||
        !GetProcessIoCounters(controller,&first)) return false;
    uint64_t before=(((uint64_t)kernel.dwHighDateTime<<32)|kernel.dwLowDateTime)+
                    (((uint64_t)user.dwHighDateTime<<32)|user.dwLowDateTime);
    int64_t epoch=wd_clock();
    bool cycles=QueryProcessCycleTime(controller,&cycles_before);
    // No status queries or polling in this interval. The private job keeps
    // a cumulative count even if a process starts and exits between samples.
    if (WaitForSingleObject(controller,(DWORD)seconds*1000)!=WAIT_TIMEOUT) return false;
    cycles=cycles && QueryProcessCycleTime(controller,&cycles_after) && cycles_after>=cycles_before;
    double elapsed=(wd_clock()-epoch)/1e7;
    if (!GetProcessTimes(controller,&a,&b,&kernel,&user) || !GetProcessIoCounters(controller,&last) ||
        !usage(&memory) ||
        !QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&final,sizeof(final),nullptr) ||
        final.ActiveProcesses!=1 || final.TotalProcesses!=initial.TotalProcesses) return false;
    uint64_t after=(((uint64_t)kernel.dwHighDateTime<<32)|kernel.dwLowDateTime)+
                   (((uint64_t)user.dwHighDateTime<<32)|user.dwLowDateTime);
    double cpu=(after-before)/1e7;
    printf("Idle %.2f s, controller CPU %.3f ms (%.5f%% of one core), private %.3f MiB, handles %lu, "
           "read %llu B write %llu B, no playback processes\n",elapsed,cpu*1000,100.*cpu/elapsed,
           memory.memory/1048576.,memory.handles,(unsigned long long)(last.ReadTransferCount-first.ReadTransferCount),
           (unsigned long long)(last.WriteTransferCount-first.WriteTransferCount));
    if (cycles) printf("Idle CPU cycles %llu\n",(unsigned long long)(cycles_after-cycles_before));
    printf("Idle operations read %llu write %llu, no new processes, private change %+.3f MiB, "
           "handles %lu to %lu, GDI %lu to %lu, USER %lu to %lu\n",
           (unsigned long long)(last.ReadOperationCount-first.ReadOperationCount),
           (unsigned long long)(last.WriteOperationCount-first.WriteOperationCount),
           ((double)memory.memory-(double)baseline.memory)/1048576.,
           baseline.handles,memory.handles,baseline.gdi,memory.gdi,baseline.user,memory.user);
    return request((WdCommand){}) && state.manual==WD_UNLOAD && !state.screen[0].pid && cpu/elapsed<=0.001;
}

static void report(const WCHAR *label,Times *data)
{
    size_t n=data->count;
    if (!n) return;
    qsort(data->values,n,sizeof(double),order);
    printf("%ls %zu samples, p50 %.1f ms p95 %.1f ms p99 %.1f ms max %.1f ms\n",
           label,n,data->values[(50*n-1)/100],data->values[(95*n-1)/100],
           data->values[(99*n-1)/100],data->values[n-1]);
}

static bool add(WdStore *db,const WCHAR *file,int64_t id)
{
    WdSource *s=calloc(1,sizeof(*s));
    WdPoster *p=calloc(1,sizeof(*p));
    bool ok=s && p && GetFullPathNameW(file,WD_PATH,s->path,nullptr) &&
        SUCCEEDED(wd_probe_source(job,s,p,nullptr)) && wd_store_add(db,s,p,0)==S_OK &&
        s->kind==(id>=3 ? WD_VIDEO : WD_PHOTO);
    free(s);
    free(p);
    return ok;
}

static bool replace(int64_t id,Times *data)
{
    int64_t start=wd_clock();
    if (!request((WdCommand){.op=WD_SET,.topology=state.topology,.asset={.id=id}}) || !wait_for(id)) {
        fprintf(stderr,"Replacement failed, %08lx status %u\n",(DWORD)state.screen[0].error,state.screen[0].reason);
        return false;
    }
    if (data) data->values[data->count++]=(wd_clock()-start)/10000.;
    return true;
}

static bool freeze_pair(void)
{
    if (!request((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE})) return false;
    Sleep(200);
    if (!request((WdCommand){})) return false;
    WdScreen a=state.screen[0];
    Sleep(450);
    if (!request((WdCommand){})) return false;
    const WdScreen *b=state.screen;
    if (!a.incoming_pid || a.incoming_pid!=b->incoming_pid || a.pid!=b->pid ||
        a.frames!=b->frames || a.incoming_frames!=b->incoming_frames ||
        a.media_ms!=b->media_ms || a.incoming_ms!=b->incoming_ms ||
        a.remaining!=b->remaining || a.opacity!=b->opacity) return false;
    return request((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO});
}

static void trace_overlap(const char *point,const WdScreen *s)
{
    fprintf(stderr,"%s %lld (PID %lu) -> %lld (PID %lu), span %u ms, alpha %u, sound %d, "
            "frames %lld/%llu, PCM %llu/%llu, gain %u/%u, time %llu/%llu ms, errors %08lx / %08lx\n",
            point,(long long)s->asset.id,s->pid,(long long)s->incoming,s->incoming_pid,
            s->overlap_ms,s->opacity,s->sound,(long long)s->frames,(unsigned long long)s->incoming_frames,
            (unsigned long long)s->audio_frames,(unsigned long long)s->incoming_audio,s->gain,s->incoming_gain,
            (unsigned long long)s->media_ms,(unsigned long long)s->incoming_ms,(DWORD)s->error,(DWORD)s->sound_error);
}

// Two real decoders with silent audio, two stills, one spanning desktop.
// Measure continuous playlist operation without repeated CLI process starts.
static bool dissolve(WdStore *db,int steps,Times *spans,Times *stopped,HANDLE *gate)
{
    WdPlaylist list={.info={.name=L"Stability",.count=4,.mode=WD_LOOP},
        .steps={{3,5,0,WD_COVER},{4,5,0,WD_CONTAIN},{1,5,0,WD_COVER},{2,5,0,WD_CONTAIN}}};
    WdSettings prefs=state.prefs;
    prefs.sound=true;
    prefs.speaker=0;
    prefs.volume=25;
    prefs.fade_ms=2000;
    prefs.updates=WD_UPDATE_MANUAL;
    Usage baseline={},current={};
    uint64_t epoch=GetTickCount64();
    int step=0;
    WdScreen initial={},last={};
    // Keep the last few seconds in the harness only. A decoder can fail
    // and be replaced by a later item before the first sampled opacity.
    // The final status alone then reports success for the wrong item.
    static struct {uint64_t time; WdScreen panel;} history[96];
    size_t records=0;
    bool blocked=*gate!=nullptr;
    DWORD waiting=0;
    uint64_t seen_at=0;
    unsigned samples=0;
    CHECK(wd_list_save(db,&list)==S_OK);
    CHECK(request((WdCommand){.op=WD_PREFS,.prefs=prefs}));
    CHECK(unload(stopped,&baseline,0,epoch));
    CHECK(request((WdCommand){.op=WD_GROUP,.members=3,.layout=WD_SPAN,.topology=state.topology,
                              .list=true,.asset={.id=list.info.id}}) && wait_for(3));
    unsigned seen[4]={},pauses=0,shortened=0;
    unsigned minimum=2000;
    uint64_t max_gap=0,max_prepare=0;
    for (step=0;step<steps;step++) {
        int64_t from=list.steps[step%4].asset,to=list.steps[(step+1)%4].asset;
        initial=last=(WdScreen){};
        samples=0;
        bool held=false;
        uint64_t previous=GetTickCount64(),limit=previous+12000,gap=0,ready=0;
        unsigned span=0;
        do {
            CHECK(WaitForSingleObject(controller,span ? 40 : 80)==WAIT_TIMEOUT);
            uint64_t sent=GetTickCount64();
            CHECK(request((WdCommand){}));
            uint64_t now=GetTickCount64();
            if (now-previous>gap) gap=now-previous;
            previous=now;
            const WdScreen *s=state.screen,*other=s+1;
            size_t slot=records++%WD_LEN(history);
            history[slot].time=now-epoch;
            history[slot].panel=*s;
            // Hold a private copy through the first attempted video-to-photo
            // preload. The same waiting process must present the photo.
            if (blocked && step==1 && s->asset.id==from && s->incoming_pid) {
                CHECK(s->incoming==to);
                if (!waiting) {
                    waiting=s->incoming_pid;
                    seen_at=now;
                    CHECK(!s->incoming_frames && !s->incoming_prepare_ms);
                }
                CHECK(s->incoming_pid==waiting);
                if (*gate && now-seen_at>=120) {
                    CloseHandle(*gate);
                    *gate=nullptr;
                    printf("Released test photo after %llu ms, waiting PID %lu\n",
                           (unsigned long long)(now-seen_at),waiting);
                }
            }
            if (sent+250<now || (s->asset.id!=from && s->asset.id!=to)) {
                fprintf(stderr,"Step %d expected %lld -> %lld at %.3f s, largest gap %llu ms, "
                        "reply %llu ms, %u samples, ready %llu ms, current %lld remaining %llu ms, "
                        "cursor %u, failures %08lx, incoming %lld elapsed %llu ms, opacity %u\n",
                        step+1,(long long)from,(long long)to,(now-epoch)/1000.,
                        (unsigned long long)gap,(unsigned long long)(now-sent),samples,(unsigned long long)ready,
                        (long long)s->asset.id,(unsigned long long)s->remaining,s->position,(DWORD)s->error,
                        (long long)s->incoming,(unsigned long long)s->incoming_ms,s->opacity);
            }
            CHECK(state.count==2 && !state.switching && s->pid && s->pid==other->pid &&
                  s->incoming_pid==other->incoming_pid && s->layout==WD_SPAN && other->layout==WD_SPAN &&
                  !other->audio_frames && !other->incoming_audio && SUCCEEDED(s->error) &&
                  s->sound!=WD_SOUND_ERROR && s->playlist==list.info.id);
            if (s->asset.id==to) break;
            CHECK(s->asset.id==from);
            if (s->overlap_ms) span=s->overlap_ms;
            if (s->incoming_prepare_ms>ready) ready=s->incoming_prepare_ms;
            if (s->incoming!=to || !s->incoming_pid || s->opacity<24 || s->opacity>230) continue;
            CHECK(s->pid!=s->incoming_pid && s->incoming_frames && s->overlap_ms>0 && s->overlap_ms<=2000);
            if (!samples) initial=*s;
            if (samples) CHECK(s->incoming_pid==initial.incoming_pid && s->pid==initial.pid &&
                               s->opacity+1>=last.opacity);
            last=*s;
            samples++;
            if (!held && !(step%31) && s->opacity>=88 && s->opacity<=145) {
                CHECK(freeze_pair());
                previous=GetTickCount64();
                held=true;
                pauses++;
            }
        } while (GetTickCount64()<limit);
        if (gap>max_gap) max_gap=gap;
        if (ready>max_prepare) max_prepare=ready;
        if (gap>250 || span<1800 || samples<3 || initial.opacity>=112 || last.opacity<=145) {
            printf("step %d %lld -> %lld prepare %llu ms, gap %llu ms, span %u ms, "
                   "%u samples opacity %u..%u, active %lu incoming %lu\n",
                   step+1,(long long)from,(long long)to,(unsigned long long)ready,(unsigned long long)gap,
                   span,samples,initial.opacity,last.opacity,state.screen[0].pid,initial.incoming_pid);
            fflush(stdout);
        }
        CHECK(state.screen[0].asset.id==to && samples>=3 && initial.opacity<112 && last.opacity>145 &&
              state.screen[0].pid==initial.incoming_pid);
        if (blocked && step==1) CHECK(!*gate && waiting==state.screen[0].pid);
        if (from>=3) {
            CHECK(last.frames>initial.frames);
            CHECK(last.audio_frames>initial.audio_frames);
            CHECK(last.gain<initial.gain);
        }
        if (to>=3) {
            CHECK(last.incoming_frames>initial.incoming_frames);
            CHECK(last.incoming_audio>initial.incoming_audio);
            CHECK(last.incoming_gain>initial.incoming_gain);
            CHECK(state.screen[0].media_ms>=last.incoming_ms);
        }
        if (initial.overlap_ms<minimum) minimum=initial.overlap_ms;
        if (initial.overlap_ms<1800) shortened++;
        spans->values[spans->count++]=initial.overlap_ms;
        seen[step%4]++;
        if (!((step+1)%40) || step+1==steps) {
            CHECK(usage(&current));
            printf("transition %d elapsed %.1f s minimum %u ms under 1800 ms %u pauses %u "
                   "private %.3f MiB handles %lu GDI %lu USER %lu\n",
                   step+1,(GetTickCount64()-epoch)/1000.,minimum,shortened,pauses,
                   current.memory/1048576.,current.handles,current.gdi,current.user);
            fflush(stdout);
        }
    }
    report(L"overlap",spans);
    printf("Longest preparation %llu ms, longest status gap %llu ms\n",
           (unsigned long long)max_prepare,(unsigned long long)max_gap);
    printf("Video-video %u, video-still %u, still-still %u, still-video %u\n",seen[0],seen[1],seen[2],seen[3]);
    CHECK(unload(stopped,&current,steps,epoch));
    CHECK(current.memory<=baseline.memory+8u*1024*1024 && current.handles<=baseline.handles+10 &&
          current.gdi<=baseline.gdi+5 && current.user<=baseline.user+5);
    CHECK(observe_idle(5));
    CHECK(!shutdown_overruns);
    return true;
cleanup:
    fprintf(stderr,"Step %d, %u overlap samples\n",step+1,samples);
    // At promotion state.screen already describes the next item. Preserve
    // both endpoints so a missed gain change differs from a frozen decoder.
    if (samples) {
        trace_overlap("first",&initial);
        trace_overlap("last",&last);
    }
    trace_overlap("now",state.screen);
    for (size_t j=records>WD_LEN(history) ? records-WD_LEN(history) : 0;j<records;j++) {
        size_t slot=j%WD_LEN(history);
        const WdScreen *s=&history[slot].panel;
        fprintf(stderr,"at %llu left %llu step %u pending %lld prepared %llu ms ",
                (unsigned long long)history[slot].time,(unsigned long long)s->remaining,s->position,
                (long long)s->pending,(unsigned long long)s->incoming_prepare_ms);
        trace_overlap("active",s);
    }
    return false;
}

int wmain(int argc,WCHAR **argv)
{
    bool blocked=argc==7 && !wcscmp(argv[1],L"--locked-photo");
    bool overlap=argc==7 && (blocked || !wcscmp(argv[1],L"--overlap"));
    if (argc!=6 && !overlap) {
        fputs("wd_soak_test SWITCHES SECONDS IMAGE1 IMAGE2 VIDEO\n"
              "wd_soak_test --overlap|--locked-photo STEPS IMAGE1 IMAGE2 SILENT1 SILENT2\n",stderr);
        return 2;
    }
    int steps=_wtoi(argv[overlap ? 2 : 1]),duration=overlap ? 0 : _wtoi(argv[2]);
    if ((steps && steps<(overlap ? 4 : 10)) || (!steps && duration<2) ||
        steps>100000 || duration<0 || duration>172800) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    int result=1;
    WdStore *db=nullptr;
    HANDLE gate=nullptr;
    bool copied=false;
    WCHAR dir[WD_PATH],temp[WD_PATH],name[120];
    Usage first={},current={};
    Times pictures={.values=calloc(steps+2,sizeof(double))},video={.values=calloc(steps+2,sizeof(double))},
          stopped={.values=calloc(steps+2,sizeof(double))};
    CHECK(pictures.values && video.values && stopped.values);
    swprintf(name,WD_LEN(name),L"soak-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(GetFullPathNameW(L".",WD_PATH,dir,nullptr) && wd_join(dir,WD_PATH,dir,name));
    CHECK(CreateDirectoryW(dir,nullptr) && SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    expected_outputs=overlap ? 2 : 1;
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_OUTPUTS",overlap ? L"2" : L"1"));
    CHECK((job=wd_job()) && (db=wd_store_open()));
    if (blocked) {
        CHECK(wd_join(temp,WD_PATH,dir,L"locked.png") && CopyFileW(argv[3],temp,TRUE));
        copied=true;
        CHECK(SetFileAttributesW(temp,FILE_ATTRIBUTE_NORMAL));
    }
    for (int i=1;i<=(overlap ? 4 : 3);i++) CHECK(add(db,blocked && i==1 ? temp : argv[2+i],i));
    if (blocked) {
        gate=CreateFileW(temp,GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        CHECK(gate!=INVALID_HANDLE_VALUE);
    }
    CHECK(wd_spawn(L"WallpaperDesk.exe",L"--tray",job,nullptr,0,&controller) && wait_for(0));
    if (overlap) {
        printf("Controller %lu, two hidden outputs, %d automatic transitions\n",state.pid,steps);
        CHECK(dissolve(db,steps,&pictures,&stopped,&gate));
        CHECK(request((WdCommand){.op=WD_QUIT}) && WaitForSingleObject(controller,4000)==WAIT_OBJECT_0);
        result=0;
        goto cleanup;
    }
    printf("Controller %lu, hidden output %d x %d, target %d changes over %d seconds\n",
           state.pid,state.screen[0].bounds.w,state.screen[0].bounds.h,steps,duration);
    for (int i=0;i<9;i++) CHECK(replace(i%3+1,nullptr));
    if (!steps) {
        CHECK(observe_idle(duration));
        CHECK(request((WdCommand){.op=WD_QUIT}) && WaitForSingleObject(controller,4000)==WAIT_OBJECT_0);
        result=0;
        goto cleanup;
    }
    CHECK(unload(&stopped,&first,0,GetTickCount64()));
    uint64_t epoch=GetTickCount64();
    for (int i=1;i<=steps;i++) {
        int id=i%5==0 ? 3 : (i-1)%5%2+1;
        CHECK(replace(id,id==3 ? &video : &pictures));
        DWORD player=state.screen[0].pid;
        uint64_t target=epoch+((uint64_t)i*duration*1000)/steps;
        uint64_t now=GetTickCount64();
        if (target>now) CHECK(WaitForSingleObject(controller,(DWORD)(target-now))==WAIT_TIMEOUT);
        CHECK(request((WdCommand){}) && state.screen[0].pid==player && !state.screen[0].pending &&
              state.screen[0].asset.id==id && SUCCEEDED(state.screen[0].error));
        if (!(i%25) || i==steps) CHECK(unload(&stopped,&current,i,epoch));
    }
    report(L"photo",&pictures);
    report(L"video",&video);
    report(L"unload",&stopped);
    printf("Process exits above 2 s: %u\n",shutdown_overruns);
    printf("Growth %.3f MiB handles %+ld GDI %+ld USER %+ld\n",
           ((double)current.memory-first.memory)/1048576.,(LONG)current.handles-(LONG)first.handles,
           (LONG)current.gdi-(LONG)first.gdi,(LONG)current.user-(LONG)first.user);
    CHECK(current.memory<=first.memory+8u*1024*1024 && current.handles<=first.handles+10 &&
          current.gdi<=first.gdi+5 && current.user<=first.user+5);
    CHECK(request((WdCommand){.op=WD_QUIT}) && WaitForSingleObject(controller,4000)==WAIT_OBJECT_0);
    CHECK(!shutdown_overruns);
    result=0;
cleanup:
    if (job) CloseHandle(job);
    if (controller) CloseHandle(controller);
    wd_store_close(db);
    if (gate && gate!=INVALID_HANDLE_VALUE) CloseHandle(gate);
    if (copied && !DeleteFileW(temp)) result=1;
    if (!result) {
        if (wd_data(temp,L"library.db")) DeleteFileW(temp);
        RemoveDirectoryW(dir);
        puts("Stability checks passed");
    }
    free(pictures.values);
    free(video.values);
    free(stopped.values);
    CoUninitialize();
    return result;
}
