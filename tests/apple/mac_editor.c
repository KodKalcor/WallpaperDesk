// Exercise AppKit sheet actions against a deterministic export queue.
#define _POSIX_C_SOURCE 200809L
#include "desk.h"
#include "sheet.h"
#include "proof.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"Mac editor:%d %s\n",__LINE__,#x); exit(1); } } while (0)
typedef struct {
    Box rect;
    long index;
    double value;
    bool enabled;
} Widget;
static Widget elements[128],root;
static unsigned used,requests,files,cancels,sessions,alerts;
static int size_requested,detail_requested,sample_requested;
static bool reject,refuse;
static double scale,split;
MacApp mac;

static Obj widget(void) { CHECK(used<128); return &elements[used++]; }
static Obj control(Obj owner,const char *name,Obj item)
{
    CHECK(owner);
    if (!strcmp(name,"endSheet:")) { CHECK(item && sessions==1); sessions--; }
    if (!strcmp(name,"labelWithString:")) return widget();
    return owner;
}
static Obj integer(Obj o,const char *s,long n)
{
    if (!strcmp(s,"selectItemAtIndex:")) ((Widget *)o)->index=n;
    return o;
}
static Obj hitbox(Obj o,const char *s,Box b)
{
    CHECK(!strcmp(s,"setFrame:"));
    ((Widget *)o)->rect=b;
    return o;
}
static Obj setting(Obj o,const char *s,bool enabled)
{
    if (!strcmp(s,"setEnabled:")) ((Widget *)o)->enabled=enabled;
    return o;
}
static Obj number(Obj o,const char *s,double d)
{
    if (!strcmp(s,"setDoubleValue:")) ((Widget *)o)->value=d;
    return o;
}
static void begin_sheet(Obj owner,const char *name,Obj child,Obj completion)
{
    CHECK(owner==mac.window && child==mac.proof_window && !completion && !sessions);
    CHECK(!strcmp(name,"beginSheet:completionHandler:"));
    sessions++;
}
static Obj popup(Obj owner,const char *name,Box rect,bool down)
{
    CHECK(owner && !strcmp(name,"initWithFrame:pullsDown:") && rect.size.w>0 && !down);
    return widget();
}

Obj wd_string(const char *s) { return (Obj)s; }
void wd_drop(Obj obj) { CHECK(obj); }
Box wd_box(Obj obj,const char *s) { CHECK(!strcmp(s,"bounds")); return ((Widget *)obj)->rect; }
Obj mac_window(Box rect,unsigned long style,const char *title)
{
    CHECK(rect.size.w>=600 && style==1 && title);
    return widget();
}
void mac_info(const char *s) { CHECK(s); alerts++; }
bool mac_export_start(int item,int target,int detail,int sample)
{
    CHECK(item==0 && sample>=-1 && sample<=2);
    size_requested=target;
    detail_requested=detail;
    sample_requested=sample;
    if (sample<0) { CHECK(!sessions); files++; }
    else { CHECK(sessions==1); requests++; }
    return !refuse;
}
void mac_export_cancel_preview(void) { cancels++; }
bool wd_proof_show(WdProof *v,Obj container,const WdComparison *pair)
{
    CHECK(!v->width && sessions && container && pair);
    if (reject) return false;
    v->width=pair->width;
    return true;
}
void wd_proof_move(WdProof *v,Extent area,double amount,double native_scale)
{
    CHECK(v->width==640 && area.w>=640 && area.h>=360 && sessions==1);
    split=amount;
    scale=native_scale;
}
void wd_proof_clear(WdProof *v) { *v=(WdProof){}; }
#undef A0
#undef A1
#undef A2
#undef A3
#undef CLS
#undef SEL
#undef NEW
#undef GET
#undef ACTION
#define CLS(x) ((Obj)&root)
#define SEL(x) ((Obj)&root)
#define NEW(x) widget()
#define GET(o,s) (o)
#define ACTION(o,s) CHECK((o) && !strcmp(s,"autorelease"))
#define A0(T,o,s) ((T)(!strcmp(s,"indexOfSelectedItem") ? ((Widget *)(o))->index : \
                       !strcmp(s,"backingScaleFactor") ? 2 : ((Widget *)(o))->value))
#define A1(T,o,s,a,x) ((T)_Generic((a *)0,Obj *:control,Box *:hitbox,long *:integer, \
                         bool *:setting,double *:number)((o),(s),(x)))
#define A2(T,o,s,a,x,b,y) _Generic((a *)0,Box *:popup,Obj *:begin_sheet)((o),(s),(x),(y))
#define A3(T,o,s,a,x,b,y,c,z) ((void)(x),widget())
#include "../../platforms/mac/sheet.c"

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    static WdComparison pair={.width=640,.height=360};
    mac.window=&root;
    mac.draft.plan.deck.count=1;
    mac.draft.plan.paths[0]="source";
    mac.draft.video[0]=true;
    mac_compare_open(0,WD_SCALE_FHD,WD_DETAIL_BALANCED);
    CHECK(mac.proof_window && requests==1 && sheet.busy && !files && sample_requested==1);
    CHECK(size_requested==WD_SCALE_FHD && detail_requested==WD_DETAIL_BALANCED);
    CHECK(!((Widget *)sheet.create)->enabled && !((Widget *)sheet.size)->enabled);
    mac_compare_command(COMPARE_CREATE);
    mac_compare_command(COMPARE_DETAIL);
    CHECK(!files && requests==1);
    mac_compare_result(&pair,1920,1080,nullptr);
    CHECK(!sheet.busy && split==0.5 && !scale && ((Widget *)sheet.create)->enabled);
    ((Widget *)sheet.slide)->value=0.3125;
    mac_compare_command(COMPARE_MOVE);
    mac_compare_command(COMPARE_ZOOM);
    CHECK(split==0.3125 && scale==2 && requests==1);
    ((Widget *)sheet.point)->index=2;
    ((Widget *)sheet.detail)->index=WD_DETAIL_SHARP;
    mac_compare_command(COMPARE_POINT);
    CHECK(requests==2 && sheet.busy && sample_requested==2 && !sheet.proof.width);
    mac_compare_result(&pair,1920,1080,nullptr);
    mac_compare_command(COMPARE_CREATE);
    CHECK(files==1 && detail_requested==WD_DETAIL_SHARP && !cancels && !sessions && !mac.proof_window);
    mac_compare_open(0,0,1);
    mac_compare_command(COMPARE_CLOSE);
    mac_compare_result(&pair,1920,1080,nullptr);
    CHECK(cancels==1 && !sessions && !mac.proof_window && !sheet.proof.width);
    mac_compare_open(0,0,1);
    mac_compare_result(nullptr,0,0,"decode failed");
    CHECK(!sheet.busy && !((Widget *)sheet.create)->enabled && ((Widget *)sheet.detail)->enabled);
    refuse=true;
    mac_compare_command(COMPARE_SIZE);
    CHECK(!sheet.busy && !((Widget *)sheet.create)->enabled);
    refuse=false;
    reject=true;
    mac_compare_command(COMPARE_POINT);
    mac_compare_result(&pair,1920,1080,nullptr);
    CHECK(!sheet.busy && !sheet.proof.width && !((Widget *)sheet.create)->enabled);
    reject=false;
    mac_compare_command(COMPARE_DETAIL);
    mac_compare_result(&pair,1920,1080,nullptr);
    mac.draft.plan.paths[0]="changed";
    mac_compare_command(COMPARE_CREATE);
    CHECK(alerts==1 && files==1 && !mac.proof_window && !sessions);
    puts("Mac editor: compare, zoom, cancel, retry and explicit export of the selected video OK");
    return 0;
}
