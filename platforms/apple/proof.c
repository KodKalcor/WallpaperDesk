#include "proof.h"
#include <math.h>
#include <string.h>
#ifdef __APPLE__
#include <dlfcn.h>
#endif

typedef struct {
    Obj (*rgb)(void);
    Obj (*provider)(Obj);
    Obj (*image)(size_t,size_t,size_t,size_t,size_t,Obj,uint32_t,Obj,const double *,bool,int);
} Images;
static Images api;

static bool load_images(void)
{
#ifdef __APPLE__
    if (!api.image || !api.rgb || !api.provider) {
#define GET_API(field,symbol) do { void *p=dlsym(RTLD_DEFAULT,#symbol); \
                                   memcpy(&api.field,&p,sizeof(p)); } while (0)
        static_assert(sizeof(api.image)==sizeof(void *));
        GET_API(rgb,CGColorSpaceCreateDeviceRGB);
        GET_API(provider,CGDataProviderCreateWithCFData);
        GET_API(image,CGImageCreate);
#undef GET_API
    }
#endif
    return api.image && api.rgb && api.provider;
}

static Obj image(int w,int h,Obj space,const uint32_t *pixels)
{
    size_t pitch=(size_t)w*4;
    // NSData makes an owned copy. The worker's WdComparison can be released
    // immediately after installing the two CGImages, even during a resize.
    Obj data=A2(Obj,CLS("NSData"),"dataWithBytes:length:",const void *,pixels,size_t,pitch*h);
    Obj provider=data ? api.provider(data) : nullptr;
    if (!provider) return nullptr;
    // kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst.
    Obj result=api.image(w,h,8,32,pitch,space,0x2002,provider,nullptr,true,0);
    oc.release_cf(provider);
    return result;
}

static void begin(void)
{
    ACTION(CLS("CATransaction"),"begin");
    FLAG(CLS("CATransaction"),"setDisableActions:",true);
}

static void end(void) { ACTION(CLS("CATransaction"),"commit"); }

void wd_proof_clear(WdProof *view)
{
    if (!view || !view->layer[0]) return;
    begin();
    for (int i=0;i<2;++i) {
        PUT(view->layer[i],"setContents:",nullptr);
        ACTION(view->layer[i],"removeFromSuperlayer");
    }
    ACTION(view->edge,"removeFromSuperlayer");
    *view=(WdProof){};
    end();
}

bool wd_proof_show(WdProof *view,Obj container,const WdComparison *pair)
{
    if (!view || !container || !pair || pair->width<=0 || pair->width>WD_PATCH_WIDTH ||
        pair->height<=0 || pair->height>WD_PATCH_HEIGHT || !load_images()) return false;
    Obj pool=NEW("NSAutoreleasePool");
    Obj space=api.rgb(),photos[2]={},layers[3]={};
    bool ok=space!=nullptr;
    for (int i=0;i<2 && ok;i++) {
        photos[i]=image(pair->width,pair->height,space,pair->pixels[i]);
        ok=photos[i]!=nullptr;
    }
    if (space) oc.release_cf(space);
    for (int i=0;i<3 && ok;i++) {
        layers[i]=GET(CLS("CALayer"),"layer");
        ok=layers[i]!=nullptr;
    }
    if (ok) {
#ifdef WD_IOS
        Obj colors=CLS("UIColor");
#else
        Obj colors=CLS("NSColor");
#endif
        begin();
        wd_proof_clear(view);
        FLAG(container,"setMasksToBounds:",true);
        PUT(container,"setBackgroundColor:",GET(GET(colors,"blackColor"),"CGColor"));
        PUT(layers[2],"setBackgroundColor:",GET(GET(colors,"whiteColor"),"CGColor"));
        PUT(layers[2],"setBorderColor:",GET(GET(colors,"systemBlueColor"),"CGColor"));
        A1(void,layers[2],"setBorderWidth:",double,0.75);
        for (int i=0;i<3;i++) {
            if (i<2) PUT(layers[i],"setContents:",photos[i]);
            PUT(container,"addSublayer:",layers[i]);
        }
        *view=(WdProof){{layers[0],layers[1]},layers[2],pair->width,pair->height};
        end();
    }
    for (int i=0;i<2;i++) if (photos[i]) oc.release_cf(photos[i]);
    wd_drop(pool);
    return ok;
}

void wd_proof_move(WdProof *view,Extent viewport,double amount,double native_scale)
{
    if (!view || !view->width || !view->height || !isfinite(amount) ||
        !(viewport.w>0 && viewport.h>0) || !isfinite(viewport.w) || !isfinite(viewport.h)) return;
    if (amount<0) amount=0;
    if (amount>1) amount=1;
    double magnification=native_scale>0 && isfinite(native_scale) ? 1/native_scale :
        fmin(viewport.w/view->width,viewport.h/view->height);
    double width=view->width*magnification,height=view->height*magnification;
    double x=(viewport.w-width)/2,y=(viewport.h-height)/2;
    double left=fmax(0,x),top=fmax(0,y);
    double cut=left+(viewport.w-2*left)*amount;
    double portion=(cut-x)/width;
    begin();
    A1(void,view->layer[0],"setFrame:",Box,box(x,y,width,height));
    FLAG(view->layer[1],"setHidden:",amount>=1);
    if (amount<1) {
        A1(void,view->layer[1],"setFrame:",Box,box(cut,y,width*(1-portion),height));
        A1(void,view->layer[1],"setContentsRect:",Box,box(portion,0,1-portion,1));
    }
    FLAG(view->edge,"setHidden:",amount<=0 || amount>=1);
    A1(void,view->edge,"setFrame:",Box,box(cut-1.25,top,2.5,viewport.h-2*top));
    end();
}
