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

static uint64_t ticks(HANDLE process)
{
    FILETIME a,b,c,d;
    if (!GetProcessTimes(process,&a,&b,&c,&d)) return 0;
    return (((uint64_t)c.dwHighDateTime<<32)|c.dwLowDateTime)+(((uint64_t)d.dwHighDateTime<<32)|d.dwLowDateTime);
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

static bool timings(const WdTimings *t,int64_t frames)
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
    for (unsigned i=0;i<WD_LEN(t->slowest);i++) {
        const WdFrameTrace *r=&t->slowest[i];
        if (!r->gap) break;
        if ((i && r->gap>t->slowest[i-1].gap) || r->read<0 || r->submit<0 || r->wake<0) return false;
        printf("frame ms: pts %.2f, gap %.2f, loop %u, read %.2f, sample-vs-due %+.2f, "
               "dispatch %.2f, timer %.2f, submit %.2f, blit %.2f, present %.2f\n",r->pts/1e4,r->gap/1e4,r->loop,
               r->read/1e4,r->ready_late/1e4,r->wake/1e4,r->timer_late/1e4,r->submit/1e4,r->blit/1e4,r->swap/1e4);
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
    HANDLE job=wd_job();
    HRESULT hr;
    int exit_code=1;
    HWND front=GetForegroundWindow();
    WdOutput outputs[WD_MAX_OUTPUTS]={};
    int count=wd_outputs(outputs);
    int index=argc>=3 ? _wtoi(argv[2]) : 0;
    int ms=argc>=4 ? _wtoi(argv[3]) : 2450;
    int fps=argc>=5 ? _wtoi(argv[4]) : 30;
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
    uint64_t before=ticks(c.process);
    int64_t run=wd_clock();
    if (WaitForSingleObject(c.process,(DWORD)ms)!=WAIT_TIMEOUT) {
        fprintf(stderr,"Player stopped after %lld frames, hr=%08lx\n",sh->frames,(DWORD)sh->result);
        goto cleanup;
    }
    PROCESS_MEMORY_COUNTERS_EX mem={.cb=sizeof(mem)};
    GetProcessMemoryInfo(c.process,(PROCESS_MEMORY_COUNTERS *)&mem,sizeof(mem));
    double cpu=100.*(ticks(c.process)-before)/(wd_clock()-run);
    int64_t pause=wd_clock();
    wd_child_control(&c,WD_FREEZE,fps);
    CHECK(expect(&c,WD_FROZEN));
    LONG64 requests=sh->requests, frames=sh->frames;
    printf("pause %.2f ms, %lld frames/%lld reads, pts %.4f, CPU(one core) %.2f%% private %.2f MiB\n",
           (wd_clock()-pause)/1e4,frames,requests,sh->last_pts/1e7,cpu,mem.PrivateUsage/1048576.);
    CHECK(s->kind==WD_PHOTO ? frames==1 && !requests : frames>=ms*0.001*10);
    CHECK(s->kind!=WD_VIDEO || frames<(int64_t)ms*fps/1000+5);
    if (s->kind==WD_VIDEO && !index) CHECK(timings((const WdTimings *)(sh+1),frames));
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
    free(s);
    free(p);
    return exit_code;
}
