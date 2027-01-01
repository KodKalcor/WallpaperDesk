#include "child.h"
#include <stdio.h>
#include <stdlib.h>
#include <psapi.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"line %d %s (win=%lu)\n",__LINE__,#test,GetLastError()); goto cleanup; } } while (0)
static bool expect(WdChild *c,WdState expected)
{
    HANDLE events[]={c->status,c->process};
    DWORD r=WaitForMultipleObjects(2,events,FALSE,WD_READY_MS);
    if (r==WAIT_OBJECT_0 && (WdState)c->shared->state==expected) return true;
    DWORD code=0;
    GetExitCodeProcess(c->process,&code);
    fprintf(stderr,"wait=%lu expected=%d got=%ld hr=%08lx exit=%lu\n",r,expected,
            c->shared->state,(DWORD)c->shared->result,code);
    return false;
}

typedef struct {
    int64_t at;
    uint64_t idle,total;
} SystemTime;

static uint64_t stamp(FILETIME f)
{
    return ((uint64_t)f.dwHighDateTime<<32)|f.dwLowDateTime;
}

static SystemTime system_time(void)
{
    FILETIME idle,kernel,user;
    if (!GetSystemTimes(&idle,&kernel,&user)) return (SystemTime){};
    return (SystemTime){.at=wd_clock(),.idle=stamp(idle),.total=stamp(kernel)+stamp(user)};
}

// Only the test parent samples overall utilisation. Use absolute deadlines
// so delays in this thread do not move the end of the observation window.
static bool watch(HANDLE process,SystemTime *samples,int *count,int64_t start,int ms)
{
    int periods=ms/1000;
    if (!periods) periods=1;
    samples[0]=system_time();
    *count=1;
    for (int i=1;i<=periods;i++) {
        int64_t until=start+(ms*WD_MS_100NS)*i/periods;
        int64_t left=until-wd_clock();
        if (left<=0 && i<periods) continue;
        DWORD wait=left>0 ? (DWORD)((left+WD_MS_100NS-1)/WD_MS_100NS) : 0;
        if (WaitForSingleObject(process,wait)!=WAIT_TIMEOUT) return false;
        samples[(*count)++]=system_time();
    }
    return true;
}

static double load_between(SystemTime a,SystemTime b)
{
    if (!a.at || b.at<=a.at || b.total<=a.total || b.idle<a.idle) return -1;
    uint64_t busy=b.total-a.total,idle=b.idle-a.idle;
    // The kernel counter includes idle time.
    return busy>idle ? 100.*(busy-idle)/busy : 0.;
}

static void system_report(const SystemTime *samples,int count)
{
    double mean=load_between(samples[0],samples[count-1]),peak=-1;
    int high=0,valid=0;
    for (int i=1;i<count;i++) {
        double pct=load_between(samples[i-1],samples[i]);
        if (pct<0) continue;
        if (pct>peak) peak=pct;
        if (pct>=90.) high++;
        valid++;
    }
    if (mean<0 || !valid) puts("system CPU unavailable");
    else printf("system CPU mean %.2f%% peak %.2f%% intervals >=90%% %d/%d\n",mean,peak,high,valid);
}

static double frame_load(const SystemTime *samples,int count,int64_t at)
{
    for (int i=1;i<count;i++)
        if (samples[i-1].at<=at && at<=samples[i].at) return load_between(samples[i-1],samples[i]);
    return -1;
}

static uint64_t ticks(HANDLE process)
{
    FILETIME a,b,c,d;
    if (!GetProcessTimes(process,&a,&b,&c,&d)) return 0;
    return stamp(c)+stamp(d);
}

static unsigned percentile(const WdTimings *t,uint64_t count,unsigned percent)
{
    uint64_t rank=(count*percent+99)/100;
    for (unsigned i=0;i<WD_LEN(t->intervals);i++) {
        if (t->intervals[i]>=rank) return i;
        rank-=t->intervals[i];
    }
    return 0;
}

static bool timings(const WdTimings *t,int64_t frames,const SystemTime *samples,int count_samples)
{
    uint64_t count=0, slow=0;
    for (unsigned i=0;i<WD_LEN(t->intervals);i++) {
        count+=t->intervals[i];
        if (i>50) slow+=t->intervals[i];
    }
    printf("draw intervals %llu, p50 %u ms p95 %u ms p99 %u ms (251 = overflow), max %.2f ms, over 50 ms %llu\n",
           (unsigned long long)count,percentile(t,count,50),percentile(t,count,95),percentile(t,count,99),
           t->longest/1e4,(unsigned long long)slow);
    printf("loops %u, longest loop interval %.2f ms\n",t->loops,t->longest_loop/1e4);
    printf("stages over 5 ms: reader-late %u, dispatch %u, timer-late %u, submit %u, "
           "blit %u, present %u, clock resets %u\n",t->reader_late,t->dispatch_late,
           t->timer_late,t->submit_slow,t->blit_slow,t->swap_slow,t->rebased);
    printf("expired surfaces skipped %u\n",t->expired);
    for (unsigned i=0;i<WD_LEN(t->slowest);i++) {
        const WdFrameTrace *r=&t->slowest[i];
        if (!r->gap) break;
        if ((i && r->gap>t->slowest[i-1].gap) || r->read<0 || r->submit<0 || r->wake<0) return false;
        printf("frame ms: pts %.2f, gap %.2f, loop %u, read %.2f, sample-vs-due %+.2f, "
               "dispatch %.2f, timer %.2f, submit %.2f, blit %.2f, present %.2f",r->pts/1e4,r->gap/1e4,r->loop,
               r->read/1e4,r->ready_late/1e4,r->wake/1e4,r->timer_late/1e4,r->submit/1e4,r->blit/1e4,r->swap/1e4);
        double pct=frame_load(samples,count_samples,r->at);
        if (pct<0) puts(", system CPU unavailable");
        else printf(", system CPU %.1f%%\n",pct);
    }
    return frames>=1 && count==(uint64_t)(frames-1);
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    if (argc<2 || argc==6 || argc>7) return 2;
    WdSource *s=calloc(1,sizeof(*s));
    WdPoster *p=calloc(1,sizeof(*p));
    WdChild c={};
    SystemTime *samples=nullptr;
    int count_samples=0;
    HANDLE job=wd_job();
    HRESULT hr;
    int exit_code=1;
    HWND front=GetForegroundWindow();
    WdOutput outputs[WD_MAX_OUTPUTS]={};
    int count=wd_outputs(outputs);
    int index=argc>=3 ? _wtoi(argv[2]) : 0;
    int ms=argc>=4 ? _wtoi(argv[3]) : 2450;
    int fps=argc>=5 ? _wtoi(argv[4]) : 30;
    CHECK(ms>0 && ms<=86400000 && wd_fps_valid(fps));
    samples=calloc((size_t)ms/1000+2,sizeof(*samples));
    CHECK(samples);
    CHECK(index>=0 && index<=WD_MAX_OUTPUTS && index<=count);
    WdRect target={0,0,1920,1080};
    if (argc==7) {
        CHECK(!index);
        target.w=_wtoi(argv[5]);
        target.h=_wtoi(argv[6]);
        CHECK(wd_valid_bitmap((unsigned)target.w,(unsigned)target.h));
    }
    CHECK(s && p && job && GetFullPathNameW(argv[1],WD_PATH,s->path,nullptr));
    hr=wd_probe_source(job,s,p,nullptr);
    if (FAILED(hr)) fprintf(stderr,"probe error %08lx\n",(DWORD)hr);
    CHECK(SUCCEEDED(hr));
    printf("probe %dx%d poster %u B\n",s->width,s->height,p->size);
    if (!index) printf("hidden target %dx%d, file %.3f fps\n",target.w,target.h,s->fps1000/1000.);
    s->id=1;
    WdLaunch o={.mode=index ? WD_MODE_DESKTOP : WD_MODE_TEST,.fps=fps,
                .bounds=index ? outputs[index-1].bounds : target};
    int64_t start=wd_clock();
    CHECK(SUCCEEDED(wd_child_open(&c,job,s,o)) && expect(&c,WD_PREPARED));
    WdChannel *sh=c.shared;
    wd_child_control(&c,WD_SHOW,fps);
    CHECK(expect(&c,WD_PLAYING));
    printf("worker first %.1f ms parent ready %.1f ms\n",sh->first_us/1e3,(wd_clock()-start)/1e4);
    printf("host-pid %lu\n",GetProcessId(c.process));
    fflush(stdout);
    if (index) CHECK(GetForegroundWindow()==front);
    ULONG64 cycles_before=0,cycles_after=0;
    bool cycles=QueryProcessCycleTime(c.process,&cycles_before);
    uint64_t before=ticks(c.process);
    int64_t run=wd_clock();
    if (!watch(c.process,samples,&count_samples,run,ms)) {
        fprintf(stderr,"Player stopped after %lld frames, hr=%08lx\n",sh->frames,(DWORD)sh->result);
        goto cleanup;
    }
    cycles=cycles && QueryProcessCycleTime(c.process,&cycles_after) && cycles_after>=cycles_before;
    PROCESS_MEMORY_COUNTERS_EX mem={.cb=sizeof(mem)};
    GetProcessMemoryInfo(c.process,(PROCESS_MEMORY_COUNTERS *)&mem,sizeof(mem));
    double cpu=100.*(ticks(c.process)-before)/(wd_clock()-run);
    int64_t pause=wd_clock();
    wd_child_control(&c,WD_FREEZE,fps);
    CHECK(expect(&c,WD_FROZEN));
    int64_t frozen=wd_clock();
    LONG64 requests=sh->requests, frames=sh->frames;
    printf("pause %.2f ms, %lld frames/%lld reads, pts %.4f, CPU(one core) %.2f%% private %.2f MiB\n",
           (frozen-pause)/1e4,frames,requests,sh->last_pts/1e7,cpu,mem.PrivateUsage/1048576.);
    system_report(samples,count_samples);
    // Keep hardware cycle counts separate from elapsed and scheduled CPU
    // time. This samples only the child player, outside its render loop.
    if (cycles) printf("host CPU cycles %llu\n",(unsigned long long)(cycles_after-cycles_before));
    CHECK(s->kind==WD_PHOTO ? frames==1 && !requests : frames>=ms*0.001*10);
    CHECK(s->kind!=WD_VIDEO || frames<(int64_t)ms*fps/1000+5);
    if (s->kind==WD_VIDEO && !index) {
        const WdTimings *t=(const WdTimings *)(sh+1);
        CHECK(t->first_shown_ms>0 && timings(t,frames,samples,count_samples));
        // Include the age of the final frame and pause acknowledgement.
        // An ideal 24 fps player can still show a 41.7 ms old frame.
        double elapsed=frozen/1e4-t->first_shown_ms;
        printf("timeline elapsed %.2f ms, last %.2f ms, lag %.2f ms\n",
               elapsed,sh->last_pts/1e4,elapsed-sh->last_pts/1e4);
    }
    Sleep(200);
    before=ticks(c.process);
    Sleep(500);
    CHECK(sh->requests==requests && sh->frames==frames);
    printf("pause: %.1f ms CPU, 0 new frames or reads\n",(ticks(c.process)-before)/1e4);
    int64_t resume=wd_clock();
    wd_child_control(&c,WD_SHOW,fps);
    CHECK(expect(&c,WD_PLAYING));
    if (s->kind==WD_VIDEO) {
        while (sh->frames<=frames && wd_clock()-resume<WD_SECOND/2) Sleep(1);
        CHECK(sh->frames>frames);
        printf("resume to next frame %.1f ms\n",(wd_clock()-resume)/1e4);
    }
    int64_t stop=wd_clock();
    wd_child_control(&c,WD_STOP,fps);
    CHECK(WaitForSingleObject(c.process,1600)==WAIT_OBJECT_0);
    printf("stop %.1f ms\n",(wd_clock()-stop)/1e4);
    CHECK(sh->state==WD_FINISHED);
    exit_code=0;
cleanup:
    wd_child_close(&c,true);
    if (job) CloseHandle(job);
    free(samples);
    free(s);
    free(p);
    return exit_code;
}
