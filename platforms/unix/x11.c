#include "x11.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/Xinerama.h>
#if __has_include(<X11/extensions/Xcomposite.h>) && __has_include(<X11/extensions/Xrender.h>)
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xrender.h>
#define WD_X_BLEND 1
#define COMPOSITE_API(F) F(XCompositeQueryExtension) F(XCompositeQueryVersion) \
    F(XCompositeRedirectWindow) F(XCompositeUnredirectWindow) F(XCompositeNameWindowPixmap)
#define RENDER_API(F) F(XRenderQueryVersion) F(XRenderFindVisualFormat) F(XRenderCreatePicture) \
    F(XRenderFreePicture) F(XRenderCreateSolidFill) F(XRenderComposite)
#endif
#include <Imlib2.h>
#include "shared.h"
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

// Keep the Wayland and headless paths independent of installed X11 libraries.
// Types come from the system headers, including the native XID width.
#define X_API(F) F(XInitThreads) F(XOpenDisplay) F(XCloseDisplay) F(XPending) F(XNextEvent) F(XFree) \
    F(XInternAtom) F(XChangeProperty) F(XStoreName) F(XSetWMHints) F(XSelectInput) \
    F(XGetWindowProperty) F(XGetWindowAttributes) F(XTranslateCoordinates) F(XSetErrorHandler) \
    F(XLowerWindow) F(XMapWindow) F(XRaiseWindow) F(XConfigureWindow) F(XCreateSimpleWindow) F(XDestroyWindow) \
    F(XChangeWindowAttributes) F(XMoveResizeWindow) F(XSync) F(XCreatePixmap) F(XFreePixmap) F(XSetWindowBackgroundPixmap) \
    F(XClearWindow) F(XCreateGC) F(XFreeGC) F(XCreateImage) F(XPutImage) F(XGetGeometry) F(XFlush)
#define SHAPE_API(F) F(XShapeQueryExtension) F(XShapeCombineRectangles)
#define SCREEN_API(F) F(XineramaQueryScreens) F(XineramaIsActive)
#define IMAGE_API(F) F(imlib_load_image_without_cache) \
    F(imlib_context_set_image) F(imlib_context_set_anti_alias) F(imlib_context_set_blend) \
    F(imlib_image_get_width) F(imlib_image_get_height) F(imlib_free_image_and_decache) \
    F(imlib_image_get_data_for_reading_only) \
    F(imlib_create_image_using_data) F(imlib_blend_image_onto_image)

#define DECLARE(name) typeof(&name) name;
static struct {
    X_API(DECLARE)
    SHAPE_API(DECLARE)
    SCREEN_API(DECLARE)
    IMAGE_API(DECLARE)
#ifdef WD_X_BLEND
    COMPOSITE_API(DECLARE)
    RENDER_API(DECLARE)
#endif
} api;

static Display *display;
static Window desktop,root,guard;
static WdRect bounds;
static int monitor;
static bool have_images,have_screens,mapped,obscured;
static Atom active_key,state_key,fullscreen_key;
static Window active,retired;
static XErrorHandler previous_error;
static bool fullscreen;

static void *library(const char *soname,const char *alternate)
{
    void *lib=wd_shared(soname);
    if (!lib) lib=wd_shared(alternate);
    return lib;
}

#define LOAD(name) do { \
    void *symbol=dlsym(lib,#name); \
    static_assert(sizeof(symbol)==sizeof(api.name)); \
    if (!symbol) return false; \
    memcpy(&api.name,&symbol,sizeof(symbol)); \
} while (0);

static bool load_x(void)
{
    void *lib=library("libX11.so.6","libX11.so");
    if (!lib) return false;
    X_API(LOAD)
    lib=library("libXext.so.6","libXext.so");
    if (!lib) return false;
    SHAPE_API(LOAD)
    return true;
}

static bool load_screens(void)
{
    void *lib=library("libXinerama.so.1","libXinerama.so");
    if (!lib) return false;
    SCREEN_API(LOAD)
    return true;
}

static bool load_images(void)
{
    // Older format modules (e.g. Alpine's Imlib2 1.12.4 png.so) resolve
    // __imlib_* from the process scope and have no DT_NEEDED for libImlib2.
    void *lib=wd_shared_scope("libImlib2.so.1",RTLD_GLOBAL);
    if (!lib) lib=wd_shared_scope("libImlib2.so",RTLD_GLOBAL);
    if (!lib) return false;
    IMAGE_API(LOAD)
    return true;
}

static bool measure(WdRect *r)
{
    Window parent;
    int x,y;
    unsigned w,h,border,depth;
    if (!api.XGetGeometry(display,root,&parent,&x,&y,&w,&h,&border,&depth)) return false;
    *r=(WdRect){0,0,(int)w,(int)h};
    if (!monitor) return w && h;
    if (!have_screens || !api.XineramaIsActive(display)) return monitor==1 && w && h;
    int n=0;
    XineramaScreenInfo *list=api.XineramaQueryScreens(display,&n);
    if (!list) return false;
    if (monitor<=n) {
        XineramaScreenInfo a=list[monitor-1];
        *r=(WdRect){a.x_org,a.y_org,a.width,a.height};
    }
    api.XFree(list);
    return monitor<=n && r->w>0 && r->h>0;
}

static Atom atom(const char *name)
{
    return api.XInternAtom(display,name,False);
}

static void property(const char *name,Atom type,const unsigned long *values,int n)
{
    api.XChangeProperty(display,desktop,atom(name),type,32,PropModeReplace,
                        (const unsigned char *)values,n);
}

// A window can disappear between a focus notification and the geometry
// query. Ignore only stale XIDs during the short, synchronous EWMH query.
static int focus_error(Display *d,XErrorEvent *event)
{
    if (d==display && (event->resourceid==active || event->resourceid==retired) &&
        (event->error_code==BadWindow || event->error_code==BadDrawable)) return 0;
    return previous_error ? previous_error(d,event) : 0;
}

static unsigned long *values(Window window,Atom key,Atom type,long limit,unsigned long *count)
{
    unsigned char *data=nullptr;
    Atom actual;
    int format;
    unsigned long more;
    int status=api.XGetWindowProperty(display,window,key,0,limit,False,type,&actual,&format,
                                      count,&more,&data);
    if (status==Success && actual==type && format==32 && !more) return (unsigned long *)data;
    if (data) api.XFree(data);
    return nullptr;
}

static bool covers_output(void)
{
    unsigned long n;
    unsigned long *states=values(active,state_key,XA_ATOM,128,&n);
    if (!states) return false;
    bool found=false;
    for (unsigned long i=0;i<n;i++) if (states[i]==fullscreen_key) found=true;
    api.XFree(states);
    if (!found) return false;
    // Ignore movement and resize notifications for ordinary windows.
    api.XSelectInput(display,active,PropertyChangeMask|StructureNotifyMask);
    XWindowAttributes attr;
    Window ignored;
    int x,y;
    return api.XGetWindowAttributes(display,active,&attr) && attr.map_state==IsViewable &&
           api.XTranslateCoordinates(display,active,root,0,0,&x,&y,&ignored) &&
           wd_covers((WdRect){x,y,attr.width,attr.height},bounds);
}

// Compositors may continue reporting the desktop as visible underneath a
// fullscreen client. Observe just the active client, without a polling timer.
static void check_focus(void)
{
    unsigned long n;
    unsigned long *id=values(root,active_key,XA_WINDOW,1,&n);
    Window next=id && n==1 ? id[0] : None;
    if (id) api.XFree(id);
    if (next==desktop || next==root) next=None;
    if (!next && !active) { fullscreen=false; return; }
    previous_error=api.XSetErrorHandler(focus_error);
    retired=active;
    if (active!=next) {
        if (active) api.XSelectInput(display,active,NoEventMask);
        active=next;
    }
    if (active) api.XSelectInput(display,active,PropertyChangeMask);
    fullscreen=active && covers_output();
    if (retired && !active) api.XSync(display,False);
    api.XSetErrorHandler(previous_error);
}

int wd_x_open(int screen,bool track_fullscreen)
{
    if (!load_x() || !api.XInitThreads() || !(display=api.XOpenDisplay(nullptr))) {
        fputs("X11 unavailable. Check DISPLAY, libX11 and libXext.\n",stderr);
        return -1;
    }
    int fd=ConnectionNumber(display);
    fcntl(fd,F_SETFD,FD_CLOEXEC);
    int event,error;
    if (!api.XShapeQueryExtension(display,&event,&error)) {
        fputs("The X server needs Shape for mouse input to pass through the wallpaper.\n",stderr);
        return -1;
    }
    monitor=screen;
    root=DefaultRootWindow(display);
    have_screens=screen>0 && load_screens();
    if (!measure(&bounds)) {
        fputs("Unknown X11 monitor. Check --screen and Xinerama.\n",stderr);
        return -1;
    }
    desktop=api.XCreateSimpleWindow(display,root,bounds.x,bounds.y,
                                    (unsigned)bounds.w,(unsigned)bounds.h,0,0,0);
    if (!desktop) return -1;
    api.XStoreName(display,desktop,"WallpaperDesk");
    XWMHints hints={.flags=InputHint,.input=False};
    api.XSetWMHints(display,desktop,&hints);
    Atom type=atom("_NET_WM_WINDOW_TYPE_DESKTOP");
    Atom states[]={atom("_NET_WM_STATE_BELOW"),atom("_NET_WM_STATE_STICKY"),
                   atom("_NET_WM_STATE_SKIP_TASKBAR"),atom("_NET_WM_STATE_SKIP_PAGER")};
    unsigned long all=0xfffffffful,pid=(unsigned long)getpid(),motif[]={2,0,0,0,0};
    property("_NET_WM_WINDOW_TYPE",XA_ATOM,&type,1);
    property("_NET_WM_STATE",XA_ATOM,states,4);
    property("_NET_WM_DESKTOP",XA_CARDINAL,&all,1);
    property("_NET_WM_PID",XA_CARDINAL,&pid,1);
    property("_MOTIF_WM_HINTS",atom("_MOTIF_WM_HINTS"),motif,5);
    api.XShapeCombineRectangles(display,desktop,ShapeInput,0,0,nullptr,0,ShapeSet,Unsorted);
    api.XSelectInput(display,desktop,VisibilityChangeMask|StructureNotifyMask);
    if (track_fullscreen) {
        active_key=atom("_NET_ACTIVE_WINDOW");
        state_key=atom("_NET_WM_STATE");
        fullscreen_key=atom("_NET_WM_STATE_FULLSCREEN");
    }
    api.XSelectInput(display,root,StructureNotifyMask|(track_fullscreen ? PropertyChangeMask : 0));
    api.XLowerWindow(display,desktop);
    api.XMapWindow(display,desktop);
    api.XSync(display,False);
    // A window manager may be starting concurrently with the session. Do not
    // charge a playlist for time spent waiting for the first MapNotify.
    uint64_t end=wd_now_ms()+350;
    bool resized=false,direct=false,covered=false;
    while (!mapped) {
        if (!wd_x_events(&covered,&resized)) return -1;
        if (mapped) break;
        uint64_t now=wd_now_ms();
        struct pollfd read={fd,POLLIN,0};
        int result=now>=end ? 0 : poll(&read,1,(int)(end-now));
        if (result<0) return -1;
        if (!result) {
            if (direct) { fputs("X11 did not map the desktop window.\n",stderr); return -1; }
            // Some window managers intentionally ignore desktop clients. Map
            // below their managed windows without waiting for a focus change.
            direct=true;
            XSetWindowAttributes attrs={.override_redirect=True};
            api.XChangeWindowAttributes(display,desktop,CWOverrideRedirect,&attrs);
            api.XMapWindow(display,desktop);
            api.XLowerWindow(display,desktop);
            api.XSync(display,False);
            end=wd_now_ms()+2000;
        }
    }
    if (track_fullscreen) check_focus();
    return fd;
}

// A renderer only connects to its parent's existing layer. Never create
// another desktop window or listen for visibility on this connection.
bool wd_x_connect_layer(unsigned long layer)
{
    if (!load_x() || !api.XInitThreads() || !(display=api.XOpenDisplay(nullptr))) return false;
    Window parent;
    int x,y;
    unsigned w,h,border,depth;
    if (!api.XGetGeometry(display,layer,&parent,&x,&y,&w,&h,&border,&depth) ||
        !w || !h || w>65535 || h>65535) return false;
    bounds=(WdRect){0,0,(int)w,(int)h};
    return true;
}

// A wallpaper is one desktop window with two child windows. Redirect only
// these children, not the desktop or other clients. The server composes its
// own pixmaps directly. No screenshots or XGetImage transfers are required.
#ifdef WD_X_BLEND
static struct {
    Window a,b,overlay;
    Pixmap map[3];
    Picture paint[3];
    bool disabled;
} mix;
static bool blend_error;
static XErrorHandler blend_previous;

static int blend_failure(Display *d,XErrorEvent *error)
{
    if (d!=display) return blend_previous ? blend_previous(d,error) : 0;
    blend_error=true;
    return 0;
}

static bool load_blend(void)
{
    void *lib=library("libXcomposite.so.1","libXcomposite.so");
    if (!lib) return false;
    COMPOSITE_API(LOAD)
    lib=library("libXrender.so.1","libXrender.so");
    if (!lib) return false;
    RENDER_API(LOAD)
    int event,error,major,minor;
    if (!api.XCompositeQueryExtension(display,&event,&error) ||
        !api.XCompositeQueryVersion(display,&major,&minor) || (!major && minor<2)) return false;
    return api.XRenderQueryVersion(display,&major,&minor) && (major>0 || minor>=10);
}

static void end_blend(void)
{
    if (!mix.a) return;
    XErrorHandler old=api.XSetErrorHandler(blend_failure);
    if (mix.overlay && desktop) api.XDestroyWindow(display,mix.overlay);
    for (unsigned i=0;i<3;i++) {
        if (mix.paint[i]) api.XRenderFreePicture(display,mix.paint[i]);
        if (mix.map[i]) api.XFreePixmap(display,mix.map[i]);
    }
    api.XCompositeUnredirectWindow(display,mix.a,CompositeRedirectAutomatic);
    api.XCompositeUnredirectWindow(display,mix.b,CompositeRedirectAutomatic);
    api.XSync(display,False);
    api.XSetErrorHandler(old);
    mix=(typeof(mix)){};
}

static bool begin_blend(Window bottom,Window top)
{
    static bool tried,loaded;
    if (!tried) { tried=true; loaded=load_blend(); }
    if (!loaded || !desktop || !bottom || !top || bottom==top) return false;
    int screen=DefaultScreen(display);
    XRenderPictFormat *visual=api.XRenderFindVisualFormat(display,DefaultVisual(display,screen));
    if (!visual) return false;
    api.XSync(display,False);
    blend_error=false;
    blend_previous=api.XSetErrorHandler(blend_failure);
    mix.a=bottom;
    mix.b=top;
    for (unsigned i=0;i<2;i++) {
        Window id=i ? top : bottom;
        api.XCompositeRedirectWindow(display,id,CompositeRedirectAutomatic);
        mix.map[i]=api.XCompositeNameWindowPixmap(display,id);
    }
    mix.map[2]=api.XCreatePixmap(display,desktop,(unsigned)bounds.w,(unsigned)bounds.h,
                                (unsigned)DefaultDepth(display,screen));
    for (unsigned i=0;i<3;i++) mix.paint[i]=api.XRenderCreatePicture(display,mix.map[i],visual,0,nullptr);
    mix.overlay=api.XCreateSimpleWindow(display,desktop,0,0,(unsigned)bounds.w,(unsigned)bounds.h,0,0,0);
    api.XSetWindowBackgroundPixmap(display,mix.overlay,mix.map[2]);
    api.XSync(display,False);
    if (blend_error) end_blend();
    api.XSetErrorHandler(blend_previous);
    return mix.overlay!=None;
}

bool wd_x_blend(unsigned long bottom,unsigned long top,unsigned weight)
{
    if (!display || !desktop || mix.disabled) return false;
    bool first=bottom!=mix.a || top!=mix.b;
    if (first) {
        end_blend();
        if (!begin_blend(bottom,top)) {
            mix.disabled=true;
            fputs("X11: XComposite and XRender are required for image blending.\n",stderr);
            return false;
        }
    }
    XRenderColor color={.alpha=(unsigned short)(weight>=WD_UNITY ? 65535 : weight)};
    Picture mask=api.XRenderCreateSolidFill(display,&color);
    unsigned w=(unsigned)bounds.w,h=(unsigned)bounds.h;
    api.XRenderComposite(display,PictOpSrc,mix.paint[0],None,mix.paint[2],0,0,0,0,0,0,w,h);
    api.XRenderComposite(display,PictOpOver,mix.paint[1],mask,mix.paint[2],0,0,0,0,0,0,w,h);
    api.XRenderFreePicture(display,mask);
    if (first) api.XMapWindow(display,mix.overlay);
    else api.XClearWindow(display,mix.overlay);
    api.XFlush(display);
    return true;
}
#else
static void end_blend(void) {}
bool wd_x_blend(unsigned long bottom,unsigned long top,unsigned weight)
{
    (void)bottom; (void)top; (void)weight;
    return false;
}
#endif

void wd_x_close(void)
{
    if (display) {
        end_blend();
        if (desktop) api.XDestroyWindow(display,desktop);
        api.XCloseDisplay(display);
    }
    display=nullptr;
    desktop=guard=None;
    active_key=state_key=fullscreen_key=None;
    active=retired=None;
    mapped=obscured=fullscreen=false;
}

bool wd_x_events(bool *covered,bool *resized)
{
    bool dirty=false;
    for (;;) {
        if (!api.XPending(display)) {
            if (!dirty) break;
            dirty=false;
            check_focus();
            continue;
        }
        XEvent event;
        api.XNextEvent(display,&event);
        if (active_key && event.type==PropertyNotify &&
            ((event.xproperty.window==root && event.xproperty.atom==active_key) ||
             (event.xproperty.window==active && event.xproperty.atom==state_key))) dirty=true;
        if (active && event.xany.window==active &&
            (event.type==ConfigureNotify || event.type==MapNotify || event.type==UnmapNotify ||
             event.type==DestroyNotify)) dirty=true;
        if (event.type==MapNotify && event.xmap.window==desktop) { mapped=true; obscured=false; }
        if (event.type==UnmapNotify && event.xunmap.window==desktop) { mapped=false; obscured=true; }
        if (event.type==VisibilityNotify && event.xvisibility.window==desktop)
            obscured=event.xvisibility.state==VisibilityFullyObscured;
        if (event.type==DestroyNotify && event.xdestroywindow.window==desktop) {
            desktop=0;
            return false;
        }
        if (event.type==ConfigureNotify && event.xconfigure.window==root) {
            WdRect area;
            if (!measure(&area)) return false;
            if (area.x!=bounds.x || area.y!=bounds.y || area.w!=bounds.w || area.h!=bounds.h) {
                bounds=area;
                api.XMoveResizeWindow(display,desktop,area.x,area.y,(unsigned)area.w,(unsigned)area.h);
                *resized=true;
                if (active_key) dirty=true;
            }
        }
    }
    *covered=obscured || fullscreen;
    return true;
}

unsigned long wd_x_layer(void)
{
    Window id=api.XCreateSimpleWindow(display,desktop,0,0,(unsigned)bounds.w,(unsigned)bounds.h,0,0,0);
    if (id) {
        api.XLowerWindow(display,id);
        api.XMapWindow(display,id);
        api.XSync(display,False);
    }
    return id;
}

// The parent clips the video when zoomed and supplies the black margins
// when contained. The sink owns neither window and cannot steal focus.
unsigned long wd_x_video_window(unsigned long layer)
{
    Window id=api.XCreateSimpleWindow(display,layer,0,0,(unsigned)bounds.w,(unsigned)bounds.h,0,0,0);
    if (id) {
        api.XMapWindow(display,id);
        api.XSync(display,False);
    }
    return id;
}

bool wd_x_video_fit(unsigned long child,int width,int height,WdFit mode)
{
    if (!child || !wd_valid_bitmap((unsigned)width,(unsigned)height)) return false;
    WdBlit fit=wd_fit(width,height,bounds.w,bounds.h,mode);
    WdRect s=fit.source,t=fit.target;
    if (s.w<=0 || s.h<=0) return false;
    int64_t w=((int64_t)t.w*width+s.w/2)/s.w;
    int64_t h=((int64_t)t.h*height+s.h/2)/s.h;
    if (w>32767 || h>32767 || !wd_valid_bitmap((unsigned)w,(unsigned)h)) return false;
    api.XMoveResizeWindow(display,child,(bounds.w-(int)w)/2,(bounds.h-(int)h)/2,(unsigned)w,(unsigned)h);
    api.XSync(display,False);
    return true;
}

// When the last decoder has been unloaded, mapping its replacement under
// an empty desktop would reveal preroll and the first, uncorrected seek.
// Put a plain child underneath the old layers and above new ones until
// the target frame (or the composed pair) is ready. No pixels are copied.
void wd_x_stage(void)
{
    if (!desktop || guard) return;
    guard=api.XCreateSimpleWindow(display,desktop,0,0,(unsigned)bounds.w,(unsigned)bounds.h,0,0,0);
    if (guard) {
        api.XLowerWindow(display,guard);
        api.XMapWindow(display,guard);
    }
}

void wd_x_present(void)
{
    if (!guard || !desktop) return;
    api.XDestroyWindow(display,guard);
    guard=None;
    api.XFlush(display);
}

void wd_x_raise(unsigned long layer)
{
    if (desktop && layer) {
        if (guard) {
            XWindowChanges changes={.sibling=guard,.stack_mode=Below};
            api.XConfigureWindow(display,layer,CWSibling|CWStackMode,&changes);
        } else api.XRaiseWindow(display,layer);
        end_blend();
        api.XSync(display,False);
    }
}

void wd_x_drop(unsigned long layer)
{
    if (desktop && layer) {
        end_blend();
        api.XDestroyWindow(display,layer);
        api.XSync(display,False);
    }
}

static bool images_available(void)
{
    static bool tried;
    if (!tried) { have_images=load_images(); tried=true; }
    return have_images;
}

static unsigned long channel(unsigned value,unsigned long mask)
{
    if (!mask) return 0;
    unsigned long low=mask&(~mask+1);
    return ((((value&255u)*(mask/low)+127)/255)*low)&mask;
}

bool wd_x_photo(unsigned long layer,const char *path,WdFit mode)
{
    int screen=DefaultScreen(display);
    unsigned w=(unsigned)bounds.w,h=(unsigned)bounds.h;
    unsigned depth=(unsigned)DefaultDepth(display,screen);
    Visual *visual=DefaultVisual(display,screen);
    if ((uint64_t)w*h>40000000 || visual->class!=TrueColor) return false;
    XImage *img=api.XCreateImage(display,visual,depth,ZPixmap,0,nullptr,w,h,32,0);
    if (!img) return false;
    uint32_t *pixels=calloc((size_t)w*h,sizeof(uint32_t));
    if (!pixels || !wd_photo_pixels(path,mode,bounds.w,bounds.h,pixels)) {
        XDestroyImage(img);
        free(pixels);
        return false;
    }
    const uint16_t endian=1;
    int order=*(const uint8_t *)&endian ? LSBFirst : MSBFirst;
    if (img->bits_per_pixel==32 && img->bytes_per_line==4*bounds.w && img->byte_order==order &&
        img->red_mask==0xff0000 && img->green_mask==0xff00 && img->blue_mask==0xff) {
        img->data=(char *)pixels;
    } else {
        img->data=calloc(h,(size_t)img->bytes_per_line);
        if (!img->data) { XDestroyImage(img); free(pixels); return false; }
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            uint32_t pixel=pixels[y*w+x];
            unsigned long color=channel(pixel>>16,img->red_mask)|channel(pixel>>8,img->green_mask)|
                                channel(pixel,img->blue_mask);
            XPutPixel(img,(int)x,(int)y,color);
        }
        free(pixels);
    }
    Pixmap map=api.XCreatePixmap(display,layer,w,h,depth);
    GC gc=api.XCreateGC(display,map,0,nullptr);
    api.XPutImage(display,map,gc,img,0,0,0,0,w,h);
    XDestroyImage(img);
    api.XFreeGC(display,gc);
    api.XSetWindowBackgroundPixmap(display,layer,map);
    api.XFreePixmap(display,map);
    api.XClearWindow(display,layer);
    api.XSync(display,False);
    return true;
}

bool wd_photo_pixels(const char *path,WdFit mode,int width,int height,uint32_t *pixels)
{
    if (!images_available()) return false;
    Imlib_Image src=api.imlib_load_image_without_cache(path);
    if (!src) return false;
    api.imlib_context_set_image(src);
    int w=api.imlib_image_get_width(),h=api.imlib_image_get_height();
    Imlib_Image dst=nullptr;
    if (wd_valid_bitmap((unsigned)w,(unsigned)h) && api.imlib_image_get_data_for_reading_only())
        dst=api.imlib_create_image_using_data(width,height,pixels);
    if (dst) {
        WdBlit r=wd_fit(w,h,width,height,mode);
        api.imlib_context_set_image(dst);
        api.imlib_context_set_blend(1);
        api.imlib_context_set_anti_alias(1);
        api.imlib_blend_image_onto_image(src,0,r.source.x,r.source.y,r.source.w,r.source.h,
                                        r.target.x,r.target.y,r.target.w,r.target.h);
        api.imlib_free_image_and_decache();
        api.imlib_context_set_image(src);
    }
    api.imlib_free_image_and_decache();
    return dst!=nullptr;
}
