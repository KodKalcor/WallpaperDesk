#include "movie.h"
#include "render.h"
#include <wayland-egl.h>
#include <EGL/egl.h>
#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>
#include "shared.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MOVIE_API(F) F(mpv_create) F(mpv_initialize) F(mpv_terminate_destroy) F(mpv_set_option_string) \
    F(mpv_wait_event) F(mpv_set_wakeup_callback) F(mpv_command_async) F(mpv_get_property) \
    F(mpv_set_property_string) F(mpv_render_context_create) F(mpv_render_context_update) \
    F(mpv_render_context_set_update_callback) F(mpv_render_context_render) F(mpv_render_context_free)
#define EGL_API(F) F(eglGetDisplay) F(eglInitialize) F(eglTerminate) F(eglGetProcAddress) \
    F(eglChooseConfig) F(eglCreateContext) F(eglDestroyContext) F(eglBindAPI) F(eglSwapInterval) \
    F(eglMakeCurrent) F(eglCreateWindowSurface) F(eglDestroySurface) F(eglSwapBuffers)
#define WINDOW_API(F) F(wl_egl_window_create) F(wl_egl_window_destroy) F(wl_egl_window_resize)
#define MEMBER(name) typeof(&name) name;
static struct { MOVIE_API(MEMBER) EGL_API(MEMBER) WINDOW_API(MEMBER) } api;

#define LOAD(name) do { \
    void *sym=dlsym(lib,#name); \
    static_assert(sizeof(sym)==sizeof(api.name)); \
    if (!sym) return false; \
    memcpy(&api.name,&sym,sizeof(sym)); \
} while (0);

static bool load_video(void)
{
    static bool loaded;
    if (loaded) return true;
    void *lib=wd_shared("libmpv.so.2");
    if (!lib) lib=wd_shared("libmpv.so.1");
    if (!lib) lib=wd_shared("libmpv.so");
    if (!lib) return false;
    MOVIE_API(LOAD)
    loaded=true;
    return true;
}

static bool load_gpu(void)
{
    static bool loaded;
    if (loaded) return true;
    void *lib=wd_shared("libwayland-egl.so.1");
    if (!lib) lib=wd_shared("libwayland-egl.so");
    if (!lib) return false;
    WINDOW_API(LOAD)
    lib=wd_shared("libEGL.so.1");
    if (!lib) lib=wd_shared("libEGL.so");
    if (!lib) return false;
    EGL_API(LOAD)
    loaded=true;
    return true;
}

typedef struct {
    struct wl_egl_window *window;
    EGLSurface surface;
    int width,height;
} Output;

struct WdMovie {
    mpv_handle *handle;
    mpv_render_context *render;
    int signal[2];
    bool started,loaded,audio;
    EGLDisplay display;
    EGLConfig config;
    EGLContext context;
    Output outputs[WD_MAX_OUTPUTS];
};

static void wakeup(void *cookie)
{
    WdMovie *m=cookie;
    int saved=errno;
    char byte=1;
    ssize_t ignored=write(m->signal[1],&byte,1);
    (void)ignored;
    errno=saved;
}

static void *gl_symbol(void *cookie,const char *name)
{
    (void)cookie;
    typeof(api.eglGetProcAddress(name)) ptr=api.eglGetProcAddress(name);
    void *symbol;
    static_assert(sizeof(ptr)==sizeof(symbol));
    memcpy(&symbol,&ptr,sizeof(ptr));
    return symbol;
}

static bool bind_output(WdMovie *m,WdTarget target)
{
    Output *out=&m->outputs[target.index];
    if (!out->window) {
        out->window=api.wl_egl_window_create(target.surface,target.width,target.height);
        if (!out->window) return false;
        out->surface=api.eglCreateWindowSurface(m->display,m->config,out->window,nullptr);
        if (!out->surface) return false;
    } else if (out->width!=target.width || out->height!=target.height)
        api.wl_egl_window_resize(out->window,target.width,target.height,0,0);
    out->width=target.width;
    out->height=target.height;
    if (!api.eglMakeCurrent(m->display,out->surface,out->surface,m->context)) return false;
    api.eglSwapInterval(m->display,0);
    return true;
}

static void current(WdMovie *m)
{
    if (!m->context) return;
    for (size_t i=0;i<WD_MAX_OUTPUTS;i++) {
        EGLSurface s=m->outputs[i].surface;
        if (s && api.eglMakeCurrent(m->display,s,s,m->context)) break;
    }
}

void wd_movie_forget(WdMovie *m,unsigned target)
{
    if (!m) return;
    Output *out=&m->outputs[target];
    if (out->surface) api.eglDestroySurface(m->display,out->surface);
    if (out->window) api.wl_egl_window_destroy(out->window);
    *out=(Output){};
}

static void gpu_close(WdMovie *m)
{
    if (!m->display) return;
    api.eglMakeCurrent(m->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) wd_movie_forget(m,i);
    if (m->context) api.eglDestroyContext(m->display,m->context);
    api.eglTerminate(m->display);
    m->context=EGL_NO_CONTEXT;
    m->display=EGL_NO_DISPLAY;
}

static bool gpu_open(WdMovie *m,struct wl_display *display,WdTarget target)
{
    if (!load_gpu()) return false;
    m->display=api.eglGetDisplay(display);
    if (!m->display || !api.eglInitialize(m->display,nullptr,nullptr) ||
        !api.eglBindAPI(EGL_OPENGL_ES_API)) return false;
    const EGLint attr[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,
                         EGL_BLUE_SIZE,8,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_NONE};
    EGLint found=0;
    if (!api.eglChooseConfig(m->display,attr,&m->config,1,&found) || !found) return false;
    const EGLint version[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    m->context=api.eglCreateContext(m->display,m->config,EGL_NO_CONTEXT,version);
    if (!m->context || !bind_output(m,target)) return false;
    const unsigned char *(*description)(unsigned);
    void *func=gl_symbol(nullptr,"glGetString");
    memcpy(&description,&func,sizeof(func));
    const char *renderer=description ? (const char *)description(0x1f01) : nullptr;
    if (renderer && (strstr(renderer,"llvmpipe") || strstr(renderer,"softpipe") ||
                     strstr(renderer,"Software Rasterizer"))) return false;
    mpv_opengl_init_params gl={.get_proc_address=gl_symbol};
    mpv_render_param gl_args[]={
        {MPV_RENDER_PARAM_API_TYPE,MPV_RENDER_API_TYPE_OPENGL},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS,&gl},
        {MPV_RENDER_PARAM_WL_DISPLAY,display},{0}
    };
    return api.mpv_render_context_create(&m->render,m->handle,gl_args)>=0;
}

WdMovie *wd_movie_open(const WdOptions *o,int index,struct wl_display *display,WdTarget first,uint64_t start_ms)
{
    if (!load_video()) {
        fputs("Wayland video requires libmpv.\n",stderr);
        return nullptr;
    }
    WdMovie *m=calloc(1,sizeof(*m));
    if (!m) return nullptr;
    if (pipe(m->signal)) { free(m); return nullptr; }
    for (int i=0;i<2;i++)
        if (fcntl(m->signal[i],F_SETFD,FD_CLOEXEC)<0 || fcntl(m->signal[i],F_SETFL,O_NONBLOCK)<0)
            goto error;
    if (!(m->handle=api.mpv_create())) goto error;
    static const char *const keys[]={"panscan","keepaspect","keepaspect","video-unscaled"};
    static const char *const values[]={"1","yes","no","yes"};
    WdFit fit=o->plan.deck.steps[index].fit;
    const char *settings[][2]={
        {"config","no"},{"load-scripts","no"},{"ytdl","no"},{"access-references","no"},
        {"sub-auto","no"},{"audio-file-auto","no"},{"input-default-bindings","no"},
        {"input-terminal","no"},{"osc","no"},{"osd-level","0"},{"audio-display","no"},
        {"vo","libmpv"},{"loop-file","inf"},{"cache","no"},{"vd-lavc-threads","2"},
        {"demuxer-max-bytes","8MiB"},{"demuxer-max-back-bytes","1MiB"},
        {"volume","0"},{"aid",o->volume ? "auto" : "no"},{keys[fit],values[fit]}
    };
    for (size_t i=0;i<sizeof(settings)/sizeof(*settings);i++)
        if (api.mpv_set_option_string(m->handle,settings[i][0],settings[i][1])<0 &&
            o->verbose) fprintf(stderr,"libmpv ignored %s\n",settings[i][0]);
    if (start_ms) {
        char time[40];
        snprintf(time,sizeof(time),"%llu.%03u",(unsigned long long)(start_ms/1000),(unsigned)(start_ms%1000));
        if (api.mpv_set_option_string(m->handle,"start",time)<0) goto error;
    }
    m->audio=o->volume!=0;
    if (api.mpv_initialize(m->handle)<0) goto error;
    if (o->software || !gpu_open(m,display,first)) {
        gpu_close(m);
        mpv_render_param sw[]={{MPV_RENDER_PARAM_API_TYPE,MPV_RENDER_API_TYPE_SW},{0}};
        if (api.mpv_render_context_create(&m->render,m->handle,sw)<0) goto error;
    }
    if (o->verbose) fprintf(stderr,"Wayland renderer: %s\n",m->context ? "EGL" : "shared memory");
    api.mpv_set_property_string(m->handle,"hwdec",m->context ? o->hwdec : "no");
    api.mpv_set_wakeup_callback(m->handle,wakeup,m);
    api.mpv_render_context_set_update_callback(m->render,wakeup,m);
    const char *args[]={"loadfile",o->plan.paths[index],nullptr};
    if (api.mpv_command_async(m->handle,1,args)<0) goto error;
    return m;
error:
    wd_movie_close(m);
    return nullptr;
}

bool wd_movie_gpu(const WdMovie *m) { return m->context!=EGL_NO_CONTEXT; }
int wd_movie_fd(const WdMovie *m) { return m ? m->signal[0] : -1; }

uint64_t wd_movie_position(WdMovie *m)
{
    double seconds=0;
    if (m && api.mpv_get_property(m->handle,"time-pos",MPV_FORMAT_DOUBLE,&seconds)>=0 &&
        seconds>0 && seconds<=86400) return (uint64_t)(1000.0*seconds+0.5);
    return 0;
}

bool wd_movie_update(WdMovie *m,bool *frame,bool *started,uint64_t *duration)
{
    char input[256];
    while (read(m->signal[0],input,sizeof(input))>0) {}
    for (;;) {
        const mpv_event *ev=api.mpv_wait_event(m->handle,0);
        if (ev->event_id==MPV_EVENT_NONE) break;
        if (ev->event_id==MPV_EVENT_SHUTDOWN ||
            (ev->event_id==MPV_EVENT_COMMAND_REPLY && ev->error<0)) return false;
        if (ev->event_id==MPV_EVENT_END_FILE) {
            mpv_event_end_file *end=ev->data;
            if (end && end->reason==MPV_END_FILE_REASON_ERROR) return false;
        }
        if (ev->event_id==MPV_EVENT_FILE_LOADED) {
            m->loaded=true;
            double seconds=0;
            if (api.mpv_get_property(m->handle,"duration",MPV_FORMAT_DOUBLE,&seconds)>=0 &&
                seconds>0 && seconds<=86400) *duration=(uint64_t)(1000.0*seconds+0.5);
        }
        if (ev->event_id==MPV_EVENT_PLAYBACK_RESTART) m->started=true;
    }
    current(m);
    *frame=(api.mpv_render_context_update(m->render)&MPV_RENDER_UPDATE_FRAME)!=0;
    *started=m->started && m->loaded;
    return true;
}

bool wd_movie_render(WdMovie *m,WdTarget target,void *pixels,size_t stride)
{
    if (wd_movie_gpu(m)) {
        if (!bind_output(m,target)) return false;
        mpv_opengl_fbo fbo={.fbo=0,.w=target.width,.h=target.height};
        int flip=1;
        mpv_render_param args[]={{MPV_RENDER_PARAM_OPENGL_FBO,&fbo},
                                  {MPV_RENDER_PARAM_FLIP_Y,&flip},{0}};
        return api.mpv_render_context_render(m->render,args)>=0 &&
               api.eglSwapBuffers(m->display,m->outputs[target.index].surface);
    }
    const uint16_t endian=1;
    int size[]={target.width,target.height};
    mpv_render_param args[]={
        {MPV_RENDER_PARAM_SW_SIZE,size},
        {MPV_RENDER_PARAM_SW_FORMAT,*(const uint8_t *)&endian ? "bgr0" : "0rgb"},
        {MPV_RENDER_PARAM_SW_STRIDE,&stride},{MPV_RENDER_PARAM_SW_POINTER,pixels},{0}
    };
    return api.mpv_render_context_render(m->render,args)>=0;
}

void wd_movie_pause(WdMovie *m,bool paused)
{
    if (m) api.mpv_set_property_string(m->handle,"pause",paused ? "yes" : "no");
}

bool wd_movie_seek(WdMovie *m,uint64_t position)
{
    if (!m || !m->started || !m->loaded || position>=WD_DAY) return false;
    char time[24];
    snprintf(time,sizeof(time),"%llu.%03u",(unsigned long long)(position/1000),
             (unsigned)(position%1000));
    const char *args[]={"seek",time,"absolute+exact",nullptr};
    if (api.mpv_command_async(m->handle,2,args)<0) return false;
    m->started=false;
    return true;
}

void wd_movie_volume(WdMovie *m,unsigned level,unsigned gain)
{
    if (!m) return;
    char volume[16];
    unsigned value=wd_mpv_level(level,gain);
    snprintf(volume,sizeof(volume),"%u.%03u",value/1000,value%1000);
    api.mpv_set_property_string(m->handle,"volume",volume);
    if ((level!=0)!=m->audio) api.mpv_set_property_string(m->handle,"aid",level ? "auto" : "no");
    m->audio=level!=0;
}

void wd_movie_close(WdMovie *m)
{
    if (!m) return;
    if (m->render) {
        current(m);
        api.mpv_render_context_set_update_callback(m->render,nullptr,nullptr);
        api.mpv_render_context_free(m->render);
    }
    if (m->handle) {
        api.mpv_set_wakeup_callback(m->handle,nullptr,nullptr);
        api.mpv_terminate_destroy(m->handle);
    }
    gpu_close(m);
    close(m->signal[0]);
    close(m->signal[1]);
    free(m);
}
