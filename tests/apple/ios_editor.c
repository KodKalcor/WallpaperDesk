// Deterministic main queue for the real mobile export controller.
#define _POSIX_C_SOURCE 200809L
#include "mobile.h"
#include "export.h"
#include "proof.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"iOS editor:%d %s\n",__LINE__,#x); exit(1); } } while (0)
#define DISPATCH_QUEUE_PRIORITY_LOW (-2)
static void dispatch_after_f(dispatch_time_t delay,int dest,void *context,Work *run)
{
    CHECK(delay>0 && dest==1);
    timer=(Call){run,context};
}
static void run_next(void)
{
    CHECK(count);
    Call next=queue[0];
    memmove(queue,queue+1,--count*sizeof(*queue));
    next.work(next.context);
}

Mobile ui;
typedef struct { double value; bool enabled; } Widget;
static Widget views[COUNT];
static double divider,pixels;
static unsigned uploads,frames,files;
static WdExportResult result;
static bool reject;
static char hint[256];

void mobile_size(void) { if (ui.compare_open) mobile_scale_layout(); }
void mobile_refresh(unsigned index) { CHECK(index==ui.row); mobile_scale_update(); }
Box wd_box(Obj obj,const char *s)
{
    if (ui.window && obj==ui.window && !strcmp(s,"bounds")) return box(0,0,390,844);
    CHECK(obj==ui.proof && !strcmp(s,"bounds"));
    return box(0,0,350,196);
}
Obj wd_string(const char *s) { return (Obj)s; }
static void scroll(Obj obj,const char *s,Point offset,bool animated)
{
    CHECK(obj==ui.scroll && !strcmp(s,"setContentOffset:animated:") && offset.y>0 && animated);
}
static void change_title(Obj obj,const char *s,Obj text,unsigned long state)
{
    CHECK(obj && !strcmp(s,"setTitle:forState:") && text && !state);
}

bool wd_proof_show(WdProof *v,Obj container,const WdComparison *pair)
{
    CHECK(!v->width && container==ui.proof && pair->width==640 && pair->height==360);
    if (reject) return false;
    v->width=pair->width;
    uploads++;
    return true;
}
void wd_proof_move(WdProof *v,Extent area,double value,double scale)
{
    CHECK(v->width==640 && area.w==350);
    divider=value;
    pixels=scale;
}
void wd_proof_clear(WdProof *v) { *v=(WdProof){}; }
const char *wd_export_message(WdExportResult code)
{
    return code==WD_EXPORT_READY ? "ready" : code==WD_EXPORT_CANCELLED ? "cancelled" : "failed";
}
WdExportResult wd_export(WdExport *job)
{
    CHECK(!strcmp(job->input,"source") && !job->path && !job->destination);
    if (atomic_load(&job->cancel)) return WD_EXPORT_CANCELLED;
    if (result!=WD_EXPORT_READY) return result;
    job->width=1920;
    job->height=1080;
    if (job->comparison) {
        frames++;
        job->comparison->width=640;
        job->comparison->height=360;
    } else {
        files++;
        job->path=strdup("copy.mp4");
        CHECK(job->path);
    }
    return result;
}

#undef GET
#undef FLAG
#undef PUT
#undef A0
#undef A1
#undef A2
#define GET(obj,s) (obj)
#define FLAG(obj,s,x) (((Widget *)(obj))->enabled=(x))
#define PUT(obj,s,x) snprintf(hint,sizeof(hint),"%s",(const char *)(x))
#define A0(T,obj,s) ((T)((Widget *)(obj))->value)
#define A1(T,obj,s,a,x) ((void)(((Widget *)(obj))->value=(x)))
#define A2(T,obj,s,a,x,b,y) _Generic((a *)0,Point *:scroll,Obj *:change_title)((obj),(s),(x),(y))
#include "../../platforms/ios/enlarge.c"

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    ui.connected=ui.active=true;
    Widget canvas={.value=3},screen={.value=3},fit={.value=WD_CONTAIN};
    ui.window=&screen;
    ui.fit=&fit;
    ui.proof=&canvas;
    ui.scroll=&ui;
    for (int i=0;i<COUNT;i++) ui.controls[i]=&views[i];
    views[SCALE_TARGET].value=WD_EXPORT_SCREEN;
    views[SCALE_DETAIL].value=WD_DETAIL_BALANCED;
    views[SCALE_SAMPLE].value=1;
    ui.draft.plan.deck.count=2;
    ui.draft.plan.deck.steps[0].seconds=37;
    ui.draft.video[0]=ui.draft.video[1]=true;
    ui.draft.plan.paths[0]=strdup("source");
    ui.draft.plan.paths[1]=strdup("source");
    CHECK(ui.draft.plan.paths[0] && ui.draft.plan.paths[1]);
    mobile_scale(UPSCALE);
    mobile_scale(SCALE_COMPARE);
    CHECK(ui.compare_open && active && !views[SCALE_START].enabled && active->work.sample==1);
    CHECK(active->work.target==WD_EXPORT_SCREEN && active->work.fit==WD_CONTAIN);
    CHECK(active->work.screen.w==1170 && active->work.screen.h==2532);
    run_next();
    run_next();
    CHECK(shown && !active && !ready && !files && uploads==1 && frames==1 && !shown->work.comparison);
    CHECK(divider==0.5 && pixels==0 && strstr(hint,"1920"));
    views[SCALE_SPLIT].value=0.25;
    mobile_scale(SCALE_SPLIT);
    mobile_scale(SCALE_ZOOM);
    CHECK(divider==0.25 && pixels==3 && !count && frames==1);

    views[SCALE_TARGET].value=WD_SCALE_FHD;
    views[SCALE_DETAIL].value=WD_DETAIL_SHARP;
    mobile_scale(SCALE_DETAIL);
    CHECK(!shown && !proof.width && active->work.detail==WD_DETAIL_SHARP);
    CHECK(active->work.target==WD_SCALE_FHD && !active->work.screen.w);
    run_next();
    ui.row=1; // Even another step with the same file must invalidate a pending frame.
    mobile_scale_update();
    run_next();
    CHECK(!active && !shown && !ui.compare_open && !proof.width && uploads==1);
    ui.row=0;
    mobile_scale(SCALE_COMPARE);
    run_next();
    mobile_scale(SCALE_COMPARE);
    run_next();
    CHECK(!active && !shown && !files && !ui.compare_open);
    mobile_scale(SCALE_START);
    CHECK(active && !active->work.comparison && timer.work && !views[SCALE_COMPARE].enabled);
    run_next();
    run_next();
    CHECK(files==1 && ready && views[SCALE_USE].enabled);
    mobile_scale(SCALE_COMPARE);
    timer.work(timer.context);
    run_next();
    run_next();
    CHECK(ready && shown && views[SCALE_USE].enabled);
    for (int i=0;i<3;i++) {
        views[SCALE_SAMPLE].value=i;
        mobile_scale(SCALE_SAMPLE);
        CHECK(active && active->work.sample==(unsigned)i && !views[SCALE_USE].enabled);
        run_next();
        run_next();
        CHECK(shown && ready && views[SCALE_USE].enabled && files==1);
    }
    reject=true;
    mobile_scale(SCALE_SAMPLE);
    run_next();
    run_next();
    CHECK(!shown && !proof.width && ready && views[SCALE_USE].enabled);
    reject=false;
    result=WD_EXPORT_FRAME;
    mobile_scale(SCALE_SAMPLE);
    run_next();
    run_next();
    CHECK(!strcmp(hint,"failed") && ready && !shown && !proof.width);
    mobile_scale(SCALE_USE);
    CHECK(!ready && !ui.compare_open && !strcmp(ui.draft.plan.paths[0],"copy.mp4"));
    CHECK(!strcmp(ui.draft.plan.paths[1],"source") && ui.draft.plan.deck.steps[0].seconds==37);
    ui.row=1;
    result=WD_EXPORT_READY;
    mobile_scale(SCALE_COMPARE);
    run_next();
    CHECK(mobile_scale_stop(true));
    mobile_scale(SCALE_COMPARE);
    Copy *new_job=active;
    run_next(); // The previous scene has disconnected and a new scene is already preparing.
    CHECK(active==new_job && !shown && ui.compare_open);
    run_next();
    run_next();
    CHECK(shown && !active && !count);
    CHECK(!mobile_scale_stop(false) && !shown && !proof.width && !ui.compare_open);
    mobile_scale(SCALE_START);
    CHECK(mobile_scale_stop(false));
    run_next();
    run_next();
    CHECK(!ready && files==1 && !count && !mobile_scale_stop(true));
    free(ui.draft.plan.paths[0]);
    free(ui.draft.plan.paths[1]);
    puts("iOS editor: preview, cancellation, cached file, row changes and reconnect OK");
    return 0;
}
