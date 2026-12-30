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
            if (FAILED(panel->error) || state.count!=1) return false;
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

static bool trace_failure(const char *phase,int iteration,int64_t started,DWORD player)
{
    DWORD code=0;
    GetExitCodeProcess(controller,&code);
    fprintf(stderr,"checkpoint %d failed at %s, %.1f ms, reply %08lx, controller %lu (%lu), "
            "previous player %lu, now %lu, error %08lx, reason %u\n", iteration,phase,
            (wd_clock()-started)/10000.,(DWORD)last_reply,GetProcessId(controller),code,
            player,state.screen[0].pid,(DWORD)state.screen[0].error,state.screen[0].reason);
    // Keep diagnostic sampling out of successful runs. The job includes
    // only this test's controller and its descendants.
    for (unsigned attempt=0;attempt<2;attempt++) {
        union {
            JOBOBJECT_BASIC_PROCESS_ID_LIST list;
            unsigned char space[sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST)+32*sizeof(ULONG_PTR)];
        } members={};
        if (QueryInformationJobObject(job,JobObjectBasicProcessIdList,&members,sizeof(members),nullptr)) {
            fprintf(stderr,"%.1f ms job processes:",(wd_clock()-started)/10000.);
            for (DWORD k=0;k<members.list.NumberOfProcessIdsInList;k++)
                fprintf(stderr," %lu",(DWORD)members.list.ProcessIdList[k]);
            fputc('\n',stderr);
        }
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
    int64_t reply=wd_clock();
    while (!quiet()) {
        if (wd_clock()-start>15*WD_SECOND) return trace_failure("job exit",iteration,start,player);
        Sleep(5);
    }
    double latency=(wd_clock()-start)/10000.;
    times->values[times->count++]=latency;
    // Keep measuring through individual slow exits. The 2-second bound
    // is still enforced on every checkpoint, including the final one.
    if (latency>2000.) {
        shutdown_overruns++;
        fprintf(stderr,"Slow process exit at %d: %.1f ms, reply %.1f ms, retired pid %lu\n",
                iteration,latency,(reply-start)/10000.,player);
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
    Usage memory={};
    if (!request((WdCommand){.op=WD_GLOBAL,.manual=WD_UNLOAD})) return false;
    Sleep(2000);
    if (!quiet() || !GetProcessTimes(controller,&a,&b,&kernel,&user) ||
        !GetProcessIoCounters(controller,&first)) return false;
    uint64_t before=(((uint64_t)kernel.dwHighDateTime<<32)|kernel.dwLowDateTime)+
                    (((uint64_t)user.dwHighDateTime<<32)|user.dwLowDateTime);
    int64_t epoch=wd_clock();
    if (WaitForSingleObject(controller,(DWORD)seconds*1000)!=WAIT_TIMEOUT) return false;
    double elapsed=(wd_clock()-epoch)/1e7;
    if (!GetProcessTimes(controller,&a,&b,&kernel,&user) || !GetProcessIoCounters(controller,&last) ||
        !usage(&memory) || !quiet()) return false;
    uint64_t after=(((uint64_t)kernel.dwHighDateTime<<32)|kernel.dwLowDateTime)+
                   (((uint64_t)user.dwHighDateTime<<32)|user.dwLowDateTime);
    double cpu=(after-before)/1e7;
    printf("Idle %.2f s, controller CPU %.3f ms (%.5f%% of one core), private %.3f MiB, handles %lu, "
           "read %llu B write %llu B, no playback processes\n",elapsed,cpu*1000,100.*cpu/elapsed,
           memory.memory/1048576.,memory.handles,(unsigned long long)(last.ReadTransferCount-first.ReadTransferCount),
           (unsigned long long)(last.WriteTransferCount-first.WriteTransferCount));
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
        s->kind==(id==3 ? WD_VIDEO : WD_PHOTO);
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

int wmain(int argc,WCHAR **argv)
{
    if (argc!=6) {
        fputs("wd_soak_test SWITCHES SECONDS IMAGE1 IMAGE2 VIDEO\n",stderr);
        return 2;
    }
    int steps=_wtoi(argv[1]),duration=_wtoi(argv[2]);
    if ((steps && steps<10) || (!steps && duration<2) || steps>100000 || duration<0 || duration>172800) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    int result=1;
    WdStore *db=nullptr;
    WCHAR dir[WD_PATH],temp[WD_PATH],name[120];
    Usage first={},current={};
    Times pictures={.values=calloc(steps+2,sizeof(double))},video={.values=calloc(steps+2,sizeof(double))},
          stopped={.values=calloc(steps+2,sizeof(double))};
    CHECK(pictures.values && video.values && stopped.values);
    swprintf(name,WD_LEN(name),L"soak-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(GetFullPathNameW(L".",WD_PATH,dir,nullptr) && wd_join(dir,WD_PATH,dir,name));
    CHECK(CreateDirectoryW(dir,nullptr) && SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_OUTPUTS",L"1"));
    CHECK((job=wd_job()) && (db=wd_store_open()));
    for (int i=1;i<=3;i++) CHECK(add(db,argv[2+i],i));
    CHECK(wd_spawn(L"WallpaperDesk.exe",L"--tray",job,nullptr,0,&controller) && wait_for(0));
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
