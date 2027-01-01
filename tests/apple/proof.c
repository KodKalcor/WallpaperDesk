// Check alignment and ownership using the same view operations as the
// native editors. No Core Graphics or window server is required here.
#include "proof.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"proof:%d %s\n",__LINE__,#x); exit(1); } } while (0)

typedef struct {
    Box frame,content;
    bool hidden,attached;
    Obj pixels;
} Layer;
static Layer surface,test_layers[6];
static int object,test_space,test_provider,photo,opens,allocated,attached,images,copies,freed;
static int fail_at;
static Obj named(const char *s) { (void)s; return &object; }
static Obj get(Obj obj,const char *s)
{
    CHECK(obj);
    if (!strcmp(s,"layer")) { CHECK(allocated<6); return &test_layers[allocated++]; }
    return &object;
}
static void action(Obj obj,const char *s)
{
    CHECK(obj);
    if (!strcmp(s,"begin")) opens++;
    else if (!strcmp(s,"commit")) { CHECK(opens>0); opens--; }
    else if (!strcmp(s,"removeFromSuperlayer")) {
        Layer *p=obj;
        CHECK(opens && p->attached && !p->pixels);
        p->attached=false;
        attached--;
    } else CHECK(false);
}
static void update(Obj obj,const char *s,Obj item)
{
    CHECK(obj && opens);
    if (!strcmp(s,"addSublayer:")) {
        CHECK(obj==&surface && item && !((Layer *)item)->attached);
        ((Layer *)item)->attached=true;
        attached++;
    } else if (!strcmp(s,"setContents:")) ((Layer *)obj)->pixels=item;
}
static void area(Obj obj,const char *s,Box b)
{
    Layer *p=obj;
    CHECK(opens && p->attached);
    if (!strcmp(s,"setFrame:")) p->frame=b;
    else if (!strcmp(s,"setContentsRect:")) p->content=b;
    else CHECK(false);
}
static void flag(Obj obj,const char *s,bool value)
{
    CHECK(obj && opens);
    if (!strcmp(s,"setHidden:")) ((Layer *)obj)->hidden=value;
}
static void scalar(Obj obj,const char *s,double value)
{
    CHECK(obj && opens && !strcmp(s,"setBorderWidth:") && value>0);
}
static Obj data_copy(Obj obj,const char *s,const void *bytes,size_t size)
{
    CHECK(obj && !strcmp(s,"dataWithBytes:length:") && bytes && size==640*360*4);
    copies++;
    return &object;
}
static void drop(Obj o) { CHECK(o==&test_provider || o==&test_space || o==&photo); freed++; }
Apple oc={.class_named=named,.release_cf=drop};
void wd_drop(Obj obj) { CHECK(obj==&object); }

#undef A0
#undef A1
#undef A2
#define A0(T,obj,s) _Generic((T *)0,Obj *:get,void *:action)((obj),(s))
#define A1(T,obj,s,a,x) _Generic((a *)0,Obj *:update,Box *:area,bool *:flag,double *:scalar)((obj),(s),(x))
#define A2(T,obj,s,a,x,b,y) data_copy((obj),(s),(x),(y))
#include "../../platforms/apple/proof.c"

static Obj rgb(void) { return &test_space; }
static Obj provide(Obj d) { CHECK(d==&object); return &test_provider; }
static Obj create(size_t w,size_t h,size_t depth,size_t bits,size_t pitch,Obj cs,
                  uint32_t flags,Obj bytes,const double *decode,bool smooth,int intent)
{
    CHECK(w==640 && h==360 && depth==8 && bits==32 && pitch==2560 && cs==&test_space);
    CHECK(flags==0x2002 && bytes==&test_provider && !decode && smooth && !intent);
    return ++images==fail_at ? nullptr : &photo;
}
static bool near_value(double a,double b) { return fabs(a-b)<0.000001; }

static void geometry(WdProof *view,Extent rect,double zoom)
{
    Layer *a=view->layer[0],*b=view->layer[1],*edge=view->edge;
    for (int i=0;i<=100;i++) {
        double f=i/100.;
        wd_proof_move(view,rect,f,zoom);
        CHECK(!opens && attached==3 && !a->hidden && a->pixels==&photo && b->pixels==&photo);
        CHECK(edge->hidden==(i==0 || i==100) && b->hidden==(i==100));
        double w=a->frame.size.w,h=a->frame.size.h;
        CHECK(near_value(w*360,h*640));
        CHECK(near_value(2*a->frame.origin.x+w,rect.w) && near_value(2*a->frame.origin.y+h,rect.h));
        if (zoom) CHECK(near_value(zoom*w,640));
        else CHECK(near_value(w,rect.w) || near_value(h,rect.h));
        if (i==100) continue;
        double x=b->frame.origin.x,left=fmax(0,a->frame.origin.x);
        CHECK(near_value(x,left+(rect.w-2*left)*f));
        CHECK(near_value(x,edge->frame.origin.x+edge->frame.size.w/2));
        CHECK(near_value(x,a->frame.origin.x+b->content.origin.x*w));
        CHECK(near_value(b->content.size.w*w,b->frame.size.w));
        CHECK(near_value(b->content.origin.x+b->content.size.w,1));
        CHECK(near_value(b->frame.origin.y,a->frame.origin.y) && near_value(b->frame.size.h,h));
    }
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    WdProof view={};
    WdComparison *pair=malloc(sizeof(*pair));
    CHECK(pair);
    pair->width=640;
    pair->height=360;
    api=(Images){rgb,provide,create};
    CHECK(wd_proof_show(&view,&surface,pair));
    geometry(&view,(Extent){340,240},0);
    geometry(&view,(Extent){740,190},0);
    geometry(&view,(Extent){741,187},2);
    geometry(&view,(Extent){220,190},1);
    geometry(&view,(Extent){180,60},3);
    CHECK(images==2 && copies==2 && freed==5);
    fail_at=4;
    CHECK(!wd_proof_show(&view,&surface,pair) && attached==3 && freed==9 && allocated==3);
    CHECK(wd_proof_show(&view,&surface,pair) && attached==3 && freed==14);
    free(pair);
    geometry(&view,(Extent){240,500},0);
    wd_proof_clear(&view);
    wd_proof_clear(&view);
    CHECK(!view.width && !attached && !opens && allocated==6 && images==6 && copies==6);
    puts("Frame comparison: six viewports, split endpoints, image lifetime and failed replacement OK");
    return 0;
}
