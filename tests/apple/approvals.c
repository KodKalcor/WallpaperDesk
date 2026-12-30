// Exercise the real main-queue logic with deterministic tasks, no network,
// no UI, no installation and no writes to the user defaults of the host.
#include "native.h"
#include "updates.h"
#include "release.h"
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"apple updates:%d: %s\n",__LINE__,#x); exit(1); } } while (0)
static long selected_mode=99;
static int64_t checked;
static unsigned opened,invoked[3];
static bool invalid;
static WdUpdateView shown;
static time_t clock_seconds=1800000000;
static void capture(const WdUpdateView *v,const char *path)
{
    shown=*v;
    if (path) {
        CHECK(!strcmp(path,"/verified.zip") && !v->busy && !v->confirming);
        opened++;
    }
}

static long number(Obj key)
{
    if (!strcmp(key,"updateMode")) return selected_mode;
    CHECK(!strcmp(key,"updateChecked"));
    return (long)checked;
}
static void save(Obj key,int64_t value)
{
    if (!strcmp(key,"updateMode")) selected_mode=(long)value;
    else { CHECK(!strcmp(key,"updateChecked")); checked=value; }
}
void wd_drop(Obj obj) { CHECK(!obj); }
Obj wd_string(const char *text) { return (Obj)text; }
#undef A1
#undef A2
#undef GET
#undef NEW
#define GET(o,s) nullptr
#define NEW(x) nullptr
#define A1(t,obj,s,a,x) ((void)(obj),(t)number(x))
#define A2(t,obj,s,a,x,b,y) save(y,x)
#define time(p) clock_seconds

bool wd_release_due(WdUpdateMode value,int64_t before,int64_t now)
{
    return value!=WD_UPDATE_MANUAL && (before>now || now-before>=WD_CHECK_INTERVAL);
}
void wd_release_clear(WdRelease *job,bool discard)
{
    CHECK(!discard);
    *job=(WdRelease){};
}
const char *wd_release_message(WdReleaseState state)
{
    return state==WD_RELEASE_MISMATCH ? "rejected" : "state";
}
void wd_release_run(WdRelease *job,WdReleaseAction operation)
{
    if (atomic_load(&job->cancel)) { job->state=WD_RELEASE_CANCELLED; return; }
    invoked[operation]++;
    if (operation==WD_RELEASE_CHECK) {
        job->package=(WdPackage){.name="update.zip",.version="1.2.3",.size=1000};
        job->state=WD_RELEASE_OFFER;
    } else if (operation==WD_RELEASE_GET) {
        CHECK(job->state==WD_RELEASE_OFFER);
        job->state=WD_RELEASE_READY;
        job->path="/verified.zip";
    } else {
        CHECK(job->state==WD_RELEASE_READY && operation==WD_RELEASE_VERIFY);
        job->state=invalid ? WD_RELEASE_MISMATCH : WD_RELEASE_VERIFIED;
    }
}

#include "../../platforms/apple/updates.c"

static void next_call(void)
{
    CHECK(count==1);
    Call call=queue[--count];
    call.work(call.context);
}

static void drain(void)
{
    for (unsigned i=0;i<6 && count;i++) next_call();
    CHECK(count==0);
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    wd_updates_active(true,capture);
    CHECK(shown.mode==WD_UPDATE_ASK && !shown.busy && !shown.available && !count);
    CHECK(scheduled==20000*NSEC_PER_MSEC);
    timer.work(timer.context);
    CHECK(shown.busy && count==1);
    drain();
    CHECK(invoked[0]==1 && !invoked[1] && !invoked[2] && shown.available);
    CHECK(checked==clock_seconds && strstr(shown.status,"1.2.3") && strstr(shown.status,"update.zip"));
    wd_updates_click(WD_NOTICE_ACCEPT);
    CHECK(!count && !shown.confirming);
    wd_updates_click(WD_NOTICE_ACTION);
    CHECK(!count && shown.confirming);
    wd_updates_click(WD_NOTICE_ACTION);
    CHECK(!count && !shown.confirming);
    wd_updates_click(WD_NOTICE_ACTION);
    wd_updates_click(WD_NOTICE_CANCEL);
    CHECK(!count && !shown.confirming && shown.available && !invoked[1]);
    wd_updates_click(WD_NOTICE_ACTION);
    wd_updates_click(WD_NOTICE_ACCEPT);
    CHECK(shown.busy && scheduled==180*NSEC_PER_MSEC);
    wd_updates_mode(WD_UPDATE_AUTO);
    CHECK(shown.mode==WD_UPDATE_ASK);
    atomic_store(&updates.job.received,510);
    timer.work(timer.context);
    CHECK(strstr(shown.status,"51 %"));
    drain();
    CHECK(!shown.confirming && !shown.busy && shown.available && invoked[1]==1 && !invoked[2] && !opened);
    wd_updates_click(WD_NOTICE_ACTION);
    wd_updates_hide();
    CHECK(!shown.confirming && !count);
    wd_updates_click(WD_NOTICE_ACTION);
    wd_updates_click(WD_NOTICE_ACCEPT);
    next_call();
    wd_updates_active(false,nullptr);
    drain();
    CHECK(!opened && invoked[2]==1 && scheduled==DISPATCH_TIME_FOREVER);
    wd_updates_active(true,capture);
    CHECK(shown.available && !shown.confirming);
    wd_updates_click(WD_NOTICE_ACTION);
    wd_updates_click(WD_NOTICE_ACCEPT);
    drain();
    CHECK(opened==1 && invoked[2]==2);
    wd_updates_refresh();
    CHECK(opened==1);
    invalid=true;
    wd_updates_click(WD_NOTICE_ACTION);
    wd_updates_click(WD_NOTICE_ACCEPT);
    drain();
    CHECK(opened==1 && !shown.available && !strcmp(shown.status,"rejected"));
    wd_updates_mode(WD_UPDATE_MANUAL);
    CHECK(selected_mode==WD_UPDATE_MANUAL && scheduled==DISPATCH_TIME_FOREVER);
    clock_seconds+=8*3600;
    timer.work(timer.context);
    CHECK(invoked[0]==1 && !count);
    wd_updates_click(WD_NOTICE_ACTION);
    wd_updates_click(WD_NOTICE_ACTION);
    drain();
    CHECK(invoked[0]==1 && !shown.available);
    wd_updates_mode(WD_UPDATE_AUTO);
    CHECK(selected_mode==WD_UPDATE_AUTO && scheduled==20000*NSEC_PER_MSEC);
    timer.work(timer.context);
    drain();
    CHECK(shown.available && invoked[0]==2 && invoked[1]==2 && invoked[2]==3 && opened==1);
    wd_updates_click(WD_NOTICE_LATER);
    CHECK(!shown.available && scheduled==WD_CHECK_INTERVAL*1000LL*NSEC_PER_MSEC);
    wd_updates_active(false,nullptr);
    puts("Apple: ask twice, skip, cancel, foreground, changed file and automatic download OK");
    return 0;
}
