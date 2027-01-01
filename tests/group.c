#include "child.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"group:%d %s (state %ld, hr %08lx)\n", \
    __LINE__,#test,c.shared ? c.shared->state : -1,c.shared ? (DWORD)c.shared->result : 0); goto done; } } while (0)

static bool wait_state(WdChild *c,WdState state)
{
    HANDLE handles[]={c->status,c->process};
    DWORD event=WaitForMultipleObjects(2,handles,FALSE,WD_READY_MS);
    return event==WAIT_OBJECT_0 && c->shared->state==(LONG)state;
}

static LONG64 read_count(volatile LONG64 *count)
{
    return InterlockedCompareExchange64(count,0,0);
}

static bool wait_drawn(WdChild *c,unsigned index,LONG64 before,unsigned mask)
{
    uint64_t start=GetTickCount64();
    while (GetTickCount64()-start<3000) {
        if (read_count(&c->shared->displayed[index])>before && (unsigned)c->shared->attached==mask) return true;
        if (WaitForSingleObject(c->process,10)!=WAIT_TIMEOUT) return false;
    }
    return false;
}

static bool run(HANDLE job,const WCHAR *path,WdLayout layout)
{
    WdSource *s=calloc(1,sizeof(*s));
    WdPoster *p=calloc(1,sizeof(*p));
    WdChild c={};
    bool ok=false;
    CHECK(s && p && GetFullPathNameW(path,WD_PATH,s->path,nullptr));
    CHECK(SUCCEEDED(wd_probe_source(job,s,p,nullptr)));
    WdLaunch o={.mode=WD_MODE_TEST,.fps=30,.fit=WD_COVER,.bounds={-320,-40,320,320},
        .group={.mode=layout,.mask=5,.panels={[0]={-320,-40,320,320},[2]={0,-40,320,320}}}};
    o.active=2;
    CHECK(FAILED(wd_child_open(&c,job,s,o)) && !c.process);
    o.active=5;
    o.translucent=true;
    CHECK(SUCCEEDED(wd_child_open(&c,job,s,o)) && wait_state(&c,WD_PREPARED));
    WdChannel *h=c.shared;
    CHECK(h->opacity==0);
    wd_child_envelope(&c,wd_envelope(WD_SECOND/4,1000,true,true));
    wd_child_route(&c,5,5,30);
    CHECK(wait_state(&c,WD_PLAYING));
    CHECK(h->opacity==64);
    wd_child_envelope(&c,wd_envelope(WD_SECOND/2,1000,true,true));
    for (int n=0;n<200 && h->opacity!=128;n++) Sleep(10);
    CHECK(h->opacity==128);
    wd_child_envelope(&c,wd_envelope(wd_clock()-WD_SECOND/2,1000,true,false));
    CHECK(WaitForSingleObject(c.status,3000)==WAIT_OBJECT_0 && h->opacity==255);
    wd_child_envelope(&c,0);
    CHECK(wait_drawn(&c,0,0,5) && wait_drawn(&c,2,0,5));
    CHECK(!read_count(&h->displayed[1]));
    if (s->kind==WD_VIDEO) {
        CHECK(wait_drawn(&c,0,8,5));
        wd_child_route(&c,1,5,30); // Keep the other panel's last picture.
        CHECK(wait_drawn(&c,0,read_count(&h->displayed[0])+2,5));
        LONG64 still=read_count(&h->displayed[2]);
        CHECK(wait_drawn(&c,0,read_count(&h->displayed[0])+5,5));
        CHECK(read_count(&h->displayed[2])==still);
        wd_child_route(&c,1,1,30);
        CHECK(wait_drawn(&c,0,read_count(&h->displayed[0]),1));
        wd_child_route(&c,5,5,30);
        CHECK(wait_drawn(&c,2,still,5));
        CHECK(read_count(&h->displayed[0])>read_count(&h->displayed[2]));
        CHECK(read_count(&h->last_pts)>0);
    } else {
        Sleep(100);
        CHECK(read_count(&h->frames)==1 && read_count(&h->requests)==0);
        wd_child_route(&c,1,1,30);
        for (int n=0;n<200 && h->attached!=1;n++) Sleep(10);
        CHECK(h->attached==1);
        wd_child_route(&c,5,5,30);
        CHECK(wait_drawn(&c,2,1,5));
        CHECK(read_count(&h->displayed[0])==1);
    }
    wd_child_route(&c,0,5,30);
    CHECK(wait_state(&c,WD_FROZEN));
    LONG64 requests=read_count(&h->requests),frames=read_count(&h->frames);
    if (s->kind==WD_VIDEO) {
        // Take all three counters while frozen. A late surface consumed
        // one read, but was intentionally never presented to either panel.
        const WdTimings *t=(const WdTimings *)(h+1);
        LONG64 decoded=frames+t->expired;
        printf("group frozen: %lld presented, %u expired, %lld reads\n",frames,t->expired,requests);
        CHECK(requests>=decoded && requests<decoded+8);
    }
    Sleep(200);
    CHECK(read_count(&h->requests)==requests && read_count(&h->frames)==frames);
    wd_child_route(&c,5,5,24);
    CHECK(wait_state(&c,WD_PLAYING));
    if (s->kind==WD_VIDEO) CHECK(wait_drawn(&c,2,read_count(&h->displayed[2]),5));
    wd_child_control(&c,WD_STOP,24);
    CHECK(WaitForSingleObject(c.process,2000)==WAIT_OBJECT_0 && h->state==WD_FINISHED);
    printf("%s %s: %lld frames, %lld reads, panel counts %lld/%lld OK\n",
           layout==WD_SPAN ? "span" : "duplicate",s->kind==WD_VIDEO ? "video" : "photo",
           h->frames,h->requests,h->displayed[0],h->displayed[2]);
    ok=true;
done:
    wd_child_close(&c,true);
    free(p);
    free(s);
    return ok;
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    if (argc<2) return 2;
    HANDLE job=wd_job();
    if (!job) return 3;
    bool ok=true;
    for (int i=1;i<argc && ok;i++) ok=run(job,argv[i],WD_SPAN) && run(job,argv[i],WD_DUPLICATE);
    CloseHandle(job);
    return ok ? 0 : 1;
}
