#include "child.h"
#include <stdio.h>
#include <stdlib.h>

// Observe a direct hidden player without the controller's retire thread.
// Hold its process handle until it signals, never address a PID by name.
static bool transition(WdChild *child,WdState expected)
{
    HANDLE handles[]={child->status,child->process};
    return WaitForMultipleObjects(2,handles,FALSE,WD_READY_MS)==WAIT_OBJECT_0 &&
           child->shared->state==(LONG)expected;
}

static bool measure(WdChild *child,int n,int play,int *overruns,double *longest)
{
    if (!transition(child,WD_PREPARED)) return false;
    wd_child_control(child,WD_SHOW,30);
    if (!transition(child,WD_PLAYING) || WaitForSingleObject(child->process,play)!=WAIT_TIMEOUT) return false;
    WdChannel *ch=child->shared;
    WdTimings *times=(WdTimings *)(ch+1);
    int64_t started=wd_clock();
    wd_child_control(child,WD_STOP,30);
    DWORD result=WaitForSingleObject(child->process,2000);
    if (result==WAIT_TIMEOUT) {
        ++*overruns;
        fprintf(stderr,"Timeout at %d, pid %lu, state %ld, stop received %lld, last mark %lld\n",
                n,GetProcessId(child->process),ch->state,times->shutdown[0],times->shutdown[7]);
        result=WaitForSingleObject(child->process,15000);
    }
    int64_t exit=wd_clock();
    double ms=(exit-started)/10000.;
    if (ms>*longest) *longest=ms;
    if (ms>180 || !(n%10) || n==1) {
        printf("%d frames %lld total %.1f ms",n,ch->frames,ms);
        int64_t prev=started;
        for (int i=0;i<9;i++) {
            int64_t now=i==8 ? exit : times->shutdown[i];
            printf(" %.1f",now && prev ? (now-prev)/10000. : -1.);
            prev=now;
        }
        putchar('\n');
        fflush(stdout);
    }
    return result==WAIT_OBJECT_0 && ch->state==WD_FINISHED && times->shutdown[7]>0;
}

int wmain(int argc,WCHAR **argv)
{
    if (argc!=4) return 2;
    wd_initialize();
    int count=_wtoi(argv[2]),play=_wtoi(argv[3]);
    if (count<1 || count>10000 || play<10 || play>60000) return 2;
    WdSource *source=calloc(1,sizeof(*source));
    WdPoster *poster=calloc(1,sizeof(*poster));
    HANDLE job=wd_job();
    int result=1,overruns=0;
    double longest=0;
    if (!source || !poster || !job || !GetFullPathNameW(argv[1],WD_PATH,source->path,nullptr) ||
        FAILED(wd_probe_source(job,source,poster,nullptr)) || source->kind!=WD_VIDEO) goto done;
    WdLaunch launch={.mode=WD_MODE_TEST,.fps=30,.bounds={0,0,1920,1080}};
    puts("iteration frames total ms | wake finish panels flush reader gpu shutdown com exit");
    for (int i=1;i<=count;i++) {
        WdChild child={};
        if (FAILED(wd_child_open(&child,job,source,launch))) goto done;
        bool ok=measure(&child,i,play,&overruns,&longest);
        wd_child_close(&child,true);
        if (!ok) { fprintf(stderr,"Failed at %d\n",i); goto done; }
    }
    printf("Completed %d shutdowns, max %.1f ms, %d over 2 s\n",count,longest,overruns);
    result=overruns>0;
done:
    if (job) CloseHandle(job);
    free(source);
    free(poster);
    return result;
}
