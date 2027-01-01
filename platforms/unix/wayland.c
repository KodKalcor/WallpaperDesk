#include "wayland.h"
#include "x11.h"
#include "movie.h"
#include "gnome.h"
#include <wayland-client.h>
#include "shared.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// Bind only the client API used by this backend. An X11-only system can run
// the same executable without a Wayland runtime.
#define CLIENT(F) F(wl_display_connect) F(wl_display_disconnect) F(wl_display_roundtrip) \
    F(wl_display_dispatch) F(wl_display_flush) F(wl_display_get_fd) F(wl_proxy_get_version) \
    F(wl_proxy_add_dispatcher) F(wl_proxy_destroy) F(wl_proxy_marshal_flags)
#define TYPES(F) F(wl_registry_interface) F(wl_compositor_interface) F(wl_surface_interface) \
    F(wl_region_interface) F(wl_shm_interface) F(wl_shm_pool_interface) F(wl_buffer_interface) \
    F(wl_output_interface) F(wl_callback_interface)
#define MEMBER(name) typeof(&name) name;
static struct {
    CLIENT(MEMBER)
    TYPES(MEMBER)
} wl;

typedef struct wl_proxy Proxy;
typedef struct wl_interface Interface;
typedef struct wl_message Message;

// Version 1 of wlr-layer-shell. Only the background layer is requested.
// The surface has an empty input region and no keyboard interactivity.
static const Interface *shell_types[5],*scalars[4];
static const Message shell_calls[]={{"get_layer_surface","no?ous",shell_types}};
static const Interface shell_type={"zwlr_layer_shell_v1",1,1,shell_calls,0,nullptr};
static const Message layer_calls[]={
    {"set_size","uu",scalars},{"set_anchor","u",scalars},
    {"set_exclusive_zone","i",scalars},{"set_margin","iiii",scalars},
    {"set_keyboard_interactivity","u",scalars},{"get_popup","o",scalars},
    {"ack_configure","u",scalars},{"destroy","",scalars}
};
static const Message layer_events[]={{"configure","uuu",scalars},{"closed","",scalars}};
static const Interface layer_type={"zwlr_layer_surface_v1",1,8,layer_calls,2,layer_events};

// On compositors supporting viewporter, one transparent pixel is enough
// to keep the surface eligible for frame feedback while the decoder is off.
static const Interface *view_types[2];
static const Message view_calls[]={{"destroy","",scalars},{"get_viewport","no",view_types}};
static const Interface view_type={"wp_viewporter",1,2,view_calls,0,nullptr};
static const Message crop_calls[]={
    {"destroy","",scalars},{"set_source","ffff",scalars},{"set_destination","ii",scalars}
};
static const Interface crop_type={"wp_viewport",1,3,crop_calls,0,nullptr};

// wp_alpha_modifier_v1 multiplies the existing surface in the compositor.
// One property commit per step, no re-upload of either still or video.
static const Interface *modifier_types[2];
static const Message modifier_calls[]={{"destroy","",scalars},{"get_surface","no",modifier_types}};
static const Interface modifier_type={"wp_alpha_modifier_v1",1,2,modifier_calls,0,nullptr};
static const Message alpha_calls[]={{"destroy","",scalars},{"set_multiplier","u",scalars}};
static const Interface alpha_type={"wp_alpha_modifier_surface_v1",1,2,alpha_calls,0,nullptr};

// GNOME uses xdg-shell v1. Only create a toplevel after the extension has
// registered our D-Bus peer. The extension, not the client, assigns its layer.
static const Interface *base_types[2],*xdg_types[1];
static const Message base_calls[]={
    {"destroy","",scalars},{"create_positioner","n",scalars},
    {"get_xdg_surface","no",base_types},{"pong","u",scalars}
};
static const Message base_events[]={{"ping","u",scalars}};
static const Interface base_type={"xdg_wm_base",1,4,base_calls,1,base_events};
static const Message xdg_calls[]={
    {"destroy","",scalars},{"get_toplevel","n",xdg_types},{"get_popup","n?oo",scalars},
    {"set_window_geometry","iiii",scalars},{"ack_configure","u",scalars}
};
static const Message xdg_events[]={{"configure","u",scalars}};
static const Interface xdg_type={"xdg_surface",1,5,xdg_calls,1,xdg_events};
static const Message top_calls[]={
    {"destroy","",scalars},{"set_parent","?o",scalars},
    {"set_title","s",scalars},{"set_app_id","s",scalars}
};
static const Message top_events[]={{"configure","iia",scalars},{"close","",scalars}};
static const Interface top_type={"xdg_toplevel",1,4,top_calls,2,top_events};

static bool load_wayland(void)
{
    static bool loaded;
    if (loaded) return true;
    void *lib=wd_shared("libwayland-client.so.0");
    if (!lib) lib=wd_shared("libwayland-client.so");
    if (!lib) return false;
#define LOAD(name) do { \
    void *sym=dlsym(lib,#name); \
    static_assert(sizeof(sym)==sizeof(wl.name)); \
    if (!sym) return false; \
    memcpy(&wl.name,&sym,sizeof(sym)); \
} while (0);
    CLIENT(LOAD)
    TYPES(LOAD)
    shell_types[0]=&layer_type;
    shell_types[1]=wl.wl_surface_interface;
    shell_types[2]=wl.wl_output_interface;
    base_types[0]=&xdg_type;
    base_types[1]=wl.wl_surface_interface;
    xdg_types[0]=&top_type;
    view_types[0]=&crop_type;
    view_types[1]=wl.wl_surface_interface;
    modifier_types[0]=&alpha_type;
    modifier_types[1]=wl.wl_surface_interface;
    loaded=true;
    return true;
}

typedef struct {
    Proxy *buffer;
    void *pixels;
    size_t bytes,stride;
    int width,height;
    bool busy;
} Frame;

typedef struct {
    WdLayer *layer;
    Proxy *output,*surface,*role,*xdg,*viewport,*alpha;
    uint32_t global,width,height,mode_w,mode_h,pending_w,pending_h;
    int scale;
    char name[WD_DISPLAY],title[WD_DISPLAY+72];
    bool shown,dirty,rotated,confirmed,shell_alpha;
    Frame buffers[2];
    Proxy *feedback;
    uint64_t waiting;
} Head;

struct WdLayer {
    struct wl_display *display;
    Proxy *registry,*compositor,*shm,*shell,*viewporter,*modifier;
    uint32_t opacity;
    const char *path,*output,*token;
    WdFit fit;
    Head heads[WD_MAX_OUTPUTS];
    bool failed,video,started;
    WdMovie *movie;
};

#define CALL(proxy,op,...) wl.wl_proxy_marshal_flags(proxy,op,nullptr,wl.wl_proxy_get_version(proxy),0 __VA_OPT__(,) __VA_ARGS__)
#define CREATE(proxy,op,type,...) wl.wl_proxy_marshal_flags(proxy,op,type,wl.wl_proxy_get_version(proxy),0,(void *)0 __VA_OPT__(,) __VA_ARGS__)
#define DROP(proxy,op) wl.wl_proxy_marshal_flags(proxy,op,nullptr,wl.wl_proxy_get_version(proxy),WL_MARSHAL_FLAG_DESTROY)

static Proxy *bind_global(WdLayer *w,uint32_t id,const Interface *type,uint32_t version)
{
    return wl.wl_proxy_marshal_flags(w->registry,WL_REGISTRY_BIND,type,version,0,
                                    id,type->name,version,(void *)0);
}

// A sparse mapping can fail with SIGBUS partway through a frame. Reserve
// the storage before handing it to the compositor, even on filesystems
// which do not implement posix_fallocate.
static bool reserve(int fd,size_t bytes)
{
    int result;
    do result=posix_fallocate(fd,0,(off_t)bytes); while (result==EINTR);
    if (!result) return true;
    if (result!=ENOSYS && result!=EOPNOTSUPP && result!=EINVAL) return false;
    static const unsigned char zeros[16384]={};
    size_t written=0;
    while (written<bytes) {
        size_t left=bytes-written;
        ssize_t n=pwrite(fd,zeros,left<sizeof(zeros) ? left : sizeof(zeros),(off_t)written);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return false;
        written+=(size_t)n;
    }
    return true;
}

static int backing_file(size_t bytes)
{
    const char *runtime=getenv("XDG_RUNTIME_DIR");
    if (!runtime || runtime[0]!='/') return -1;
    size_t n=strlen(runtime)+30;
    char *template=malloc(n);
    if (!template) return -1;
    snprintf(template,n,"%s/wallpaperdesk-XXXXXX",runtime);
    int fd=mkstemp(template);
    if (fd>=0) {
        if (unlink(template) || fcntl(fd,F_SETFD,FD_CLOEXEC)<0 ||
            !reserve(fd,bytes)) {
            close(fd);
            fd=-1;
        }
    }
    free(template);
    return fd;
}

static int feedback(const void *cookie,void *object,uint32_t opcode,const Message *msg,union wl_argument *args);

static bool request_frame(Head *h)
{
    if (h->feedback) return true;
    h->feedback=CREATE(h->surface,WL_SURFACE_FRAME,wl.wl_callback_interface);
    if (!h->feedback || wl.wl_proxy_add_dispatcher(h->feedback,feedback,h,nullptr)) return false;
    h->waiting=wd_now_ms();
    return true;
}

static bool paint(Head *head)
{
    WdLayer *w=head->layer;
    if (!head->width || !head->height || head->width>16384 || head->height>16384) return false;
    bool watch=!w->path;
    int scale=watch ? 1 : head->scale;
    while (scale>1 && !wd_valid_bitmap(head->width*(unsigned)scale,head->height*(unsigned)scale)) scale--;
    int width=(int)head->width*scale,height=(int)head->height*scale;
    if (watch && w->viewporter) {
        if (!head->viewport)
            head->viewport=CREATE(w->viewporter,1,&crop_type,head->surface);
        if (!head->viewport) return false;
        CALL(head->viewport,2,width,height);
        width=height=1;
    }
    if ((int64_t)width*height>40000000) return false;
    int bytes=width*height*4;
    int fd=backing_file((size_t)bytes);
    if (fd<0) return false;
    bool ok;
    if (watch) ok=request_frame(head);
    else {
        void *pixels=mmap(nullptr,(size_t)bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        if (pixels==MAP_FAILED) { close(fd); return false; }
        ok=wd_photo_pixels(w->path,w->fit,width,height,pixels);
        munmap(pixels,(size_t)bytes);
    }
    Proxy *pool=ok ? CREATE(w->shm,WL_SHM_CREATE_POOL,wl.wl_shm_pool_interface,fd,bytes) : nullptr;
    close(fd);
    if (!pool) return false;
    Proxy *buffer=CREATE(pool,WL_SHM_POOL_CREATE_BUFFER,wl.wl_buffer_interface,
                         0,width,height,width*4,watch ? WL_SHM_FORMAT_ARGB8888 : WL_SHM_FORMAT_XRGB8888);
    DROP(pool,WL_SHM_POOL_DESTROY);
    if (!buffer) return false;
    CALL(head->surface,WL_SURFACE_SET_BUFFER_SCALE,scale);
    CALL(head->surface,WL_SURFACE_ATTACH,buffer,0,0);
    CALL(head->surface,WL_SURFACE_DAMAGE,0,0,(int)head->width,(int)head->height);
    CALL(head->surface,WL_SURFACE_COMMIT);
    // The compositor owns its reference to the storage. The client never
    // writes to it again, including during a resize or output scale change.
    DROP(buffer,WL_BUFFER_DESTROY);
    head->shown=true;
    head->dirty=false;
    return true;
}

static void drop_frame(Frame *f)
{
    if (f->buffer) DROP(f->buffer,WL_BUFFER_DESTROY);
    if (f->pixels) munmap(f->pixels,f->bytes);
    *f=(Frame){};
}

static int feedback(const void *cookie,void *object,uint32_t opcode,const Message *msg,union wl_argument *args)
{
    (void)opcode; (void)args;
    if (!strcmp(msg->name,"release")) ((Frame *)cookie)->busy=false;
    else if (!strcmp(msg->name,"done")) {
        Head *head=(Head *)cookie;
        wl.wl_proxy_destroy(object);
        head->feedback=nullptr;
        head->waiting=0;
    }
    return 0;
}

static WdTarget target(Head *h)
{
    int scale=h->scale;
    while (scale>1 && !wd_valid_bitmap(h->width*(unsigned)scale,h->height*(unsigned)scale)) scale--;
    return (WdTarget){(unsigned)(h-h->layer->heads),(struct wl_surface *)h->surface,
                      (int)h->width*scale,(int)h->height*scale};
}

static bool allocate_frame(WdLayer *w,Frame *f,WdTarget t)
{
    if (f->buffer && f->width==t.width && f->height==t.height) return true;
    drop_frame(f);
    f->stride=((size_t)t.width*4u+63u)&~(size_t)63u;
    f->bytes=f->stride*(size_t)t.height;
    f->width=t.width;
    f->height=t.height;
    int fd=backing_file(f->bytes);
    if (fd<0) return false;
    f->pixels=mmap(nullptr,f->bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if (f->pixels==MAP_FAILED) { close(fd); f->pixels=nullptr; return false; }
    Proxy *pool=CREATE(w->shm,WL_SHM_CREATE_POOL,wl.wl_shm_pool_interface,fd,(int)f->bytes);
    close(fd);
    if (!pool) return false;
    f->buffer=CREATE(pool,WL_SHM_POOL_CREATE_BUFFER,wl.wl_buffer_interface,
                     0,t.width,t.height,(int)f->stride,WL_SHM_FORMAT_XRGB8888);
    DROP(pool,WL_SHM_POOL_DESTROY);
    return f->buffer && !wl.wl_proxy_add_dispatcher(f->buffer,feedback,f,nullptr);
}

static bool draw_video(Head *h)
{
    WdLayer *w=h->layer;
    if (!h->width || !h->height || h->width>16384 || h->height>16384) return false;
    WdTarget t=target(h);
    if ((int64_t)t.width*t.height>40000000) return false;
    Frame *buffer=nullptr;
    if (!wd_movie_gpu(w->movie)) {
        for (size_t i=0;i<2;i++) if (!h->buffers[i].busy) { buffer=h->buffers+i; break; }
        if (!buffer) return true;
        if (!allocate_frame(w,buffer,t)) return false;
    }
    if (!request_frame(h)) return false;
    CALL(h->surface,WL_SURFACE_SET_BUFFER_SCALE,t.width/(int)h->width);
    if (!wd_movie_render(w->movie,t,buffer ? buffer->pixels : nullptr,buffer ? buffer->stride : 0))
        return false;
    if (buffer) {
        buffer->busy=true;
        CALL(h->surface,WL_SURFACE_ATTACH,buffer->buffer,0,0);
        CALL(h->surface,WL_SURFACE_DAMAGE,0,0,(int)h->width,(int)h->height);
        CALL(h->surface,WL_SURFACE_COMMIT);
    }
    h->dirty=false;
    if (w->started) h->shown=true;
    return true;
}

static void release_head(Head *head)
{
    if (head->feedback) wl.wl_proxy_destroy(head->feedback);
    if (head->alpha) DROP(head->alpha,0);
    if (head->viewport) DROP(head->viewport,0);
    for (size_t i=0;i<2;i++) drop_frame(head->buffers+i);
    if (head->layer) wd_movie_forget(head->layer->movie,(unsigned)(head-head->layer->heads));
    if (head->role) DROP(head->role,head->xdg ? 0u : 7u);
    if (head->xdg) DROP(head->xdg,0);
    if (head->surface) DROP(head->surface,WL_SURFACE_DESTROY);
    if (head->output) wl.wl_proxy_destroy(head->output);
    *head=(Head){};
}

static int head_event(const void *data,void *object,uint32_t opcode,const Message *msg,union wl_argument *args)
{
    (void)opcode;
    Head *head=(Head *)data;
    if (object==head->output) {
        if (!strcmp(msg->name,"name") && args[0].s)
            snprintf(head->name,sizeof(head->name),"%s",args[0].s);
        if (!strcmp(msg->name,"scale") && args[0].i>0 && args[0].i<=8) {
            if (head->scale!=args[0].i && head->shown) head->dirty=true;
            head->scale=args[0].i;
        }
        if (head->layer->token && !strcmp(msg->name,"mode") && (args[0].u&WL_OUTPUT_MODE_CURRENT)
            && args[1].i>0 && args[2].i>0) {
            head->mode_w=(uint32_t)args[1].i;
            head->mode_h=(uint32_t)args[2].i;
        }
        if (head->layer->token && !strcmp(msg->name,"geometry"))
            head->rotated=(args[7].i&1)!=0;
    } else if (object==head->xdg) {
        // A zero-size configure lets the client choose. Start at the current
        // mode, then accept the compositor's logical size, including fractions.
        uint32_t scale=(uint32_t)head->scale;
        uint32_t width=head->pending_w ? head->pending_w : (head->rotated ? head->mode_h : head->mode_w)/scale;
        uint32_t height=head->pending_h ? head->pending_h : (head->rotated ? head->mode_w : head->mode_h)/scale;
        CALL(head->xdg,4,args[0].u);
        if (head->title[0] && !head->confirmed) {
            if (!wd_shell_confirm(head->title)) {
                head->layer->failed=true;
                return 0;
            }
            head->confirmed=true;
            head->shell_alpha=wd_shell_opacity(head->title,head->layer->opacity>>24,true);
        }
        if (!width || !height) head->layer->failed=true;
        if (width!=head->width || height!=head->height) head->dirty=true;
        head->width=width;
        head->height=height;
    } else if (object==head->role && head->xdg) {
        if (!strcmp(msg->name,"close")) {
            release_head(head);
        } else if (!strcmp(msg->name,"configure")) {
            head->pending_w=args[0].i>0 ? (uint32_t)args[0].i : 0;
            head->pending_h=args[1].i>0 ? (uint32_t)args[1].i : 0;
        }
    } else if (object==head->role) {
        if (!strcmp(msg->name,"closed")) {
            release_head(head);
        } else if (!strcmp(msg->name,"configure")) {
            head->width=args[1].u;
            head->height=args[2].u;
            CALL(head->role,6,args[0].u);
            head->dirty=true;
        }
    }
    return 0;
}

static int registry_event(const void *data,void *object,uint32_t opcode,const Message *msg,union wl_argument *args)
{
    (void)object;
    (void)opcode;
    WdLayer *w=(WdLayer *)data;
    if (object==w->shell) {
        CALL(w->shell,3,args[0].u);
        return 0;
    }
    uint32_t id=args[0].u;
    if (!strcmp(msg->name,"global_remove")) {
        for (size_t i=0;i<WD_MAX_OUTPUTS;i++) if (w->heads[i].global==id) release_head(&w->heads[i]);
        return 0;
    }
    const char *type=args[1].s;
    uint32_t v=args[2].u;
    if (!strcmp(type,"wl_compositor") && v>=3 && !w->compositor)
        w->compositor=bind_global(w,id,wl.wl_compositor_interface,3);
    if (!strcmp(type,"wl_shm") && !w->shm) w->shm=bind_global(w,id,wl.wl_shm_interface,1);
    if (!w->path && !strcmp(type,view_type.name) && !w->viewporter)
        w->viewporter=bind_global(w,id,&view_type,1);
    if (w->path && !w->token && !strcmp(type,modifier_type.name) && !w->modifier)
        w->modifier=bind_global(w,id,&modifier_type,1);
    const Interface *protocol=w->token ? &base_type : &shell_type;
    if (!strcmp(type,protocol->name) && !w->shell) {
        w->shell=bind_global(w,id,protocol,1);
        if (w->token && (!w->shell || wl.wl_proxy_add_dispatcher(w->shell,registry_event,w,nullptr)))
            w->failed=true;
    }
    if (!strcmp(type,"wl_output")) for (size_t i=0;i<WD_MAX_OUTPUTS;i++) {
        Head *head=&w->heads[i];
        if (head->output) continue;
        *head=(Head){.layer=w,.global=id,.scale=1};
        head->output=bind_global(w,id,wl.wl_output_interface,v<4 ? v : 4);
        if (!head->output || wl.wl_proxy_add_dispatcher(head->output,head_event,head,nullptr))
            w->failed=true;
        break;
    }
    return 0;
}

static bool attach(Head *head)
{
    WdLayer *w=head->layer;
    head->surface=CREATE(w->compositor,WL_COMPOSITOR_CREATE_SURFACE,wl.wl_surface_interface);
    if (!head->surface) return false;
    if (w->modifier) {
        head->alpha=CREATE(w->modifier,1,&alpha_type,head->surface);
        if (!head->alpha) return false;
        CALL(head->alpha,1,w->opacity);
    }
    Proxy *region=CREATE(w->compositor,WL_COMPOSITOR_CREATE_REGION,wl.wl_region_interface);
    if (!region) return false;
    CALL(head->surface,WL_SURFACE_SET_INPUT_REGION,region);
    DROP(region,WL_REGION_DESTROY);
    if (w->token) {
        if (!head->name[0]) return false;
        head->xdg=CREATE(w->shell,2,&xdg_type,head->surface);
        if (!head->xdg || wl.wl_proxy_add_dispatcher(head->xdg,head_event,head,nullptr)) return false;
        head->role=CREATE(head->xdg,1,&top_type);
        if (!head->role || wl.wl_proxy_add_dispatcher(head->role,head_event,head,nullptr)) return false;
        static unsigned sequence;
        snprintf(head->title,sizeof(head->title),"WallpaperDesk %s %u %s",w->token,++sequence,head->name);
        CALL(head->role,3,"io.github.kodkalcor.WallpaperDesk.Wallpaper");
        CALL(head->role,2,head->title);
        CALL(head->surface,WL_SURFACE_COMMIT);
        return true;
    }
    head->role=CREATE(w->shell,0,&layer_type,head->surface,head->output,0u,"wallpaperdesk");
    if (!head->role || wl.wl_proxy_add_dispatcher(head->role,head_event,head,nullptr)) return false;
    CALL(head->role,0,0u,0u);
    CALL(head->role,1,15u);
    CALL(head->role,2,-1);
    CALL(head->surface,WL_SURFACE_COMMIT);
    return true;
}

static bool reconcile(WdLayer *w)
{
    for (size_t i=0;i<WD_MAX_OUTPUTS;i++) {
        Head *head=&w->heads[i];
        // Hot-plug: wl_output.name arrives after the initial registry event.
        if (!head->output || (w->token && !head->name[0])) continue;
        if (!head->role && (!strcmp(w->output,"*") || !strcmp(w->output,head->name)))
            if (!attach(head)) return false;
        if (head->dirty && !w->video && !paint(head)) return false;
    }
    return !w->failed && (wl.wl_display_flush(w->display)>=0 || errno==EAGAIN);
}

static WdLayer *open_layer(const char *output,const char *path,WdFit fit,const WdOptions *o,int index,uint64_t start_ms)
{
    if (!load_wayland()) return nullptr;
    WdLayer *w=calloc(1,sizeof(*w));
    if (!w) return nullptr;
    *w=(WdLayer){.display=wl.wl_display_connect(nullptr),.path=path,.fit=fit,.output=output,
                 .token=wd_shell_token(),.video=o!=nullptr};
    if (!w->display) goto error;
    w->registry=CREATE((Proxy *)w->display,WL_DISPLAY_GET_REGISTRY,wl.wl_registry_interface);
    if (!w->registry || wl.wl_proxy_add_dispatcher(w->registry,registry_event,w,nullptr) ||
        wl.wl_display_roundtrip(w->display)<0 || !w->compositor || !w->shm || !w->shell ||
        wl.wl_display_roundtrip(w->display)<0 || !reconcile(w)) goto error;
    for (int attempt=0;attempt<3;attempt++) {
        if (wl.wl_display_roundtrip(w->display)<0 || !reconcile(w)) goto error;
        for (size_t i=0;i<WD_MAX_OUTPUTS;i++) {
            Head *h=&w->heads[i];
            if (h->shown) return w;
            if (w->video && h->surface && h->width && h->height && h->width<=16384 && h->height<=16384) {
                w->movie=wd_movie_open(o,index,w->display,target(h),start_ms);
                if (!w->movie) goto error;
                return w;
            }
        }
    }
error:
    wd_layer_close(w);
    return nullptr;
}

int wd_layer_fd(WdLayer *w)
{
    return w ? wl.wl_display_get_fd(w->display) : -1;
}

bool wd_layer_process(WdLayer *w)
{
    struct pollfd fd={wd_layer_fd(w),POLLIN,0};
    if (poll(&fd,1,0)<=0) return true;
    return wl.wl_display_dispatch(w->display)>=0 && reconcile(w);
}

void wd_layer_close(WdLayer *w)
{
    if (!w) return;
    if (w->display) {
        wd_movie_close(w->movie);
        w->movie=nullptr;
        for (size_t i=0;i<WD_MAX_OUTPUTS;i++) release_head(&w->heads[i]);
        if (w->shell && w->token) DROP(w->shell,0);
        else if (w->shell) wl.wl_proxy_destroy(w->shell);
        if (w->viewporter) DROP(w->viewporter,0);
        if (w->modifier) DROP(w->modifier,0);
        if (w->shm) wl.wl_proxy_destroy(w->shm);
        if (w->compositor) wl.wl_proxy_destroy(w->compositor);
        if (w->registry) wl.wl_proxy_destroy(w->registry);
        wl.wl_display_flush(w->display);
        wl.wl_display_disconnect(w->display);
    }
    free(w);
}

WdLayer *wd_layer_photo(const char *output,const char *path,WdFit fit)
{
    return open_layer(output,path,fit,nullptr,-1,0);
}

WdLayer *wd_layer_video(const WdOptions *o,int index,uint64_t start_ms)
{
    return open_layer(o->output,o->plan.paths[index],o->plan.deck.steps[index].fit,o,index,start_ms);
}

uint64_t wd_layer_position(WdLayer *w)
{
    return wd_movie_position(w->movie);
}

bool wd_layer_seek(WdLayer *w,uint64_t ms)
{
    if (!w || !wd_movie_seek(w->movie,ms)) return false;
    w->started=false;
    for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) w->heads[i].shown=false;
    return true;
}

WdLayer *wd_layer_watch(const char *output)
{
    return open_layer(output,nullptr,WD_CONTAIN,nullptr,-1,0);
}

int wd_layer_movie_fd(const WdLayer *w)
{
    return w ? wd_movie_fd(w->movie) : -1;
}

bool wd_layer_update(WdLayer *w,bool *ready,uint64_t *duration)
{
    if (!wd_layer_process(w)) return false;
    if (!w->movie) return true;
    bool frame=false,started=false;
    if (!wd_movie_update(w->movie,&frame,&started,duration)) return false;
    bool draw=frame || (!w->started && started);
    w->started=started;
    for (size_t i=0;i<WD_MAX_OUTPUTS;i++) {
        Head *head=w->heads+i;
        if (!head->width || !head->height || !head->surface) continue;
        if (draw) head->dirty=true;
        if (head->dirty && (draw || started) && !draw_video(head)) return false;
        if (head->shown) *ready=true;
    }
    return wl.wl_display_flush(w->display)>=0 || errno==EAGAIN;
}

bool wd_layer_hidden(const WdLayer *w,uint64_t now)
{
    if (w && wd_layer_can_blend(w) && !w->opacity) return false;
    if (!w || (w->path && (!w->video || !w->started))) return false;
    for (size_t i=0;i<WD_MAX_OUTPUTS;i++) {
        const Head *h=&w->heads[i];
        if (h->surface && (!h->feedback || (w->video && now<h->waiting+900))) return false;
    }
    return true;
}

bool wd_layer_can_blend(const WdLayer *w)
{
    if (!w) return false;
    if (w->modifier) return true;
    if (w->token) for (size_t i=0;i<WD_MAX_OUTPUTS;i++)
        if (w->heads[i].shell_alpha) return true;
    return false;
}

bool wd_layer_opacity(WdLayer *w,unsigned opacity)
{
    if (!wd_layer_can_blend(w)) return false;
    uint32_t factor=opacity*UINT32_C(65537);
    if (factor==w->opacity || (w->token && (factor>>24)==(w->opacity>>24))) return true;
    w->opacity=factor;
    for (size_t i=0;i<WD_MAX_OUTPUTS;i++) {
        Head *head=w->heads+i;
        if (head->shell_alpha && !wd_shell_opacity(head->title,factor>>24,false)) return false;
        if (!head->alpha) continue;
        CALL(head->alpha,1,factor);
        CALL(head->surface,WL_SURFACE_COMMIT);
    }
    return wl.wl_display_flush(w->display)>=0 || errno==EAGAIN;
}

void wd_layer_pause(WdLayer *w,bool paused)
{
    if (w) wd_movie_pause(w->movie,paused);
}

void wd_layer_volume(WdLayer *w,unsigned level,unsigned gain)
{
    if (w) wd_movie_volume(w->movie,level,gain);
}
