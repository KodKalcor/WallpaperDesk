#include "gstreamer.h"
#include <stdio.h>
#ifdef WD_GSTREAMER
#include "shared.h"
#include "x11.h"
#include <gst/gst.h>
#include <gst/video/videooverlay.h>
#include <stdlib.h>
#include <string.h>

// The portable archive must still start on a system without GStreamer.
// Resolve these libraries only for a video that actually needs them.
#define CORE(F) F(gst_init_check) F(gst_element_factory_make) F(gst_object_ref_sink) F(gst_object_unref) \
    F(gst_filename_to_uri) F(gst_element_get_bus) F(gst_bus_get_pollfd) F(gst_bus_pop) \
    F(gst_mini_object_unref) F(gst_message_parse_error) F(gst_element_query_duration) F(gst_element_query_position) \
    F(gst_element_seek_simple) F(gst_element_set_state) F(gst_element_get_state) \
    F(gst_pad_get_current_caps) F(gst_caps_get_structure) F(gst_structure_get_int) F(gst_structure_get_fraction)
#define OVERLAY(F) F(gst_video_overlay_set_window_handle) F(gst_video_overlay_handle_events) F(gst_video_overlay_expose)
#define OBJECT(F) F(g_object_set) F(g_object_get) F(g_signal_emit_by_name)
#define BASE(F) F(g_free) F(g_error_free)
#define MEMBER(name) typeof(&name) name;
static struct { CORE(MEMBER) OVERLAY(MEMBER) OBJECT(MEMBER) BASE(MEMBER) } api;

#define LOAD(name) do { \
    void *sym=dlsym(lib,#name); \
    static_assert(sizeof(sym)==sizeof(api.name)); \
    if (!sym) return false; \
    memcpy(&api.name,&sym,sizeof(sym)); \
} while (0);

static bool initialize(void)
{
    void *lib=wd_shared_scope("libgstreamer-1.0.so.0",RTLD_GLOBAL);
    if (!lib) lib=wd_shared_scope("libgstreamer-1.0.so",RTLD_GLOBAL);
    if (!lib) return false;
    CORE(LOAD)
    lib=wd_shared("libgstvideo-1.0.so.0");
    if (!lib) lib=wd_shared("libgstvideo-1.0.so");
    if (!lib) return false;
    OVERLAY(LOAD)
    lib=wd_shared("libgobject-2.0.so.0");
    if (!lib) lib=wd_shared("libgobject-2.0.so");
    if (!lib) return false;
    OBJECT(LOAD)
    lib=wd_shared("libglib-2.0.so.0");
    if (!lib) lib=wd_shared("libglib-2.0.so");
    if (!lib) return false;
    BASE(LOAD)
    return api.gst_init_check(nullptr,nullptr,nullptr);
}

struct WdGst {
    GstElement *play,*sink;
    GstBus *bus;
    GPollFD fd;
    WdFit fit;
    unsigned long window;
    unsigned flags;
    uint64_t start_ms;
    bool sound,verbose;
};

// GstPlayFlags values from playsink. Do not select text, visualizations,
// external subtitles or a sound device for a muted wallpaper.
enum { VIDEO=0x1, AUDIO=0x2, SOFT_VOLUME=0x10, FORCE_SOFTWARE=0x1000 };

static GstElement *make(const char *factory)
{
    GstElement *element=api.gst_element_factory_make(factory,nullptr);
    if (element) api.gst_object_ref_sink(element);
    return element;
}

WdGst *wd_gst_open(const WdOptions *o,int index,unsigned long layer,uint64_t start_ms)
{
    static bool tried,loaded;
    if (!tried) { loaded=initialize(); tried=true; }
    if (!loaded || !layer) return nullptr;
    WdGst *g=calloc(1,sizeof(*g));
    if (!g) return nullptr;
    g->fit=o->plan.deck.steps[index].fit;
    g->start_ms=start_ms;
    g->verbose=o->verbose;
    g->play=make("playbin");
    g->sink=make("ximagesink");
    if (!g->play || !g->sink) goto error;
    g->bus=api.gst_element_get_bus(g->play);
    if (!g->bus) goto error;
    api.gst_bus_get_pollfd(g->bus,&g->fd);
    if (g->fd.fd<0 || !(g->window=wd_x_video_window(layer))) goto error;
    api.g_object_set(g->sink,"force-aspect-ratio",FALSE,"enable-last-sample",FALSE,nullptr);
    api.gst_video_overlay_set_window_handle((GstVideoOverlay *)g->sink,g->window);
    api.gst_video_overlay_handle_events((GstVideoOverlay *)g->sink,FALSE);

    // GStreamer must receive a URI produced from a validated local path.
    // Never interpolate a filename into a pipeline description.
    char *uri=api.gst_filename_to_uri(o->plan.paths[index],nullptr);
    if (!uri) goto error;
    g->flags=VIDEO|SOFT_VOLUME;
    if (o->software || !strcmp(o->hwdec,"no")) g->flags|=FORCE_SOFTWARE;
    GstElement *audio=make("autoaudiosink");
    if (audio) {
        api.g_object_set(g->play,"audio-sink",audio,nullptr);
        api.gst_object_unref(audio);
        g->sound=true;
        if (o->volume) g->flags|=AUDIO;
    }
    api.g_object_set(g->play,"uri",uri,"video-sink",g->sink,"flags",g->flags,"mute",TRUE,"volume",0.,nullptr);
    api.g_free(uri);
    if (api.gst_element_set_state(g->play,GST_STATE_PAUSED)==GST_STATE_CHANGE_FAILURE) goto error;
    return g;
error:
    wd_gst_close(g);
    return nullptr;
}

int wd_gst_fd(const WdGst *g)
{
    return g ? g->fd.fd : -1;
}

uint64_t wd_gst_position(WdGst *g)
{
    gint64 ns=0;
    if (api.gst_element_query_position(g->play,GST_FORMAT_TIME,&ns) && ns>0 && ns<=86400*GST_SECOND)
        return (uint64_t)ns/GST_MSECOND;
    return 0;
}

static bool scale(WdGst *g)
{
    GstPad *pad=nullptr;
    int index=-1;
    api.g_object_get(g->play,"current-video",&index,nullptr);
    if (index<0) return false;
    api.g_signal_emit_by_name(g->play,"get-video-pad",index,&pad);
    if (!pad) return false;
    GstCaps *caps=api.gst_pad_get_current_caps(pad);
    api.gst_object_unref(pad);
    if (!caps) return false;
    const GstStructure *info=api.gst_caps_get_structure(caps,0);
    int w=0,h=0,n=1,d=1;
    if (info) {
        api.gst_structure_get_int(info,"width",&w);
        api.gst_structure_get_int(info,"height",&h);
        api.gst_structure_get_fraction(info,"pixel-aspect-ratio",&n,&d);
    }
    api.gst_mini_object_unref((GstMiniObject *)caps);
    if (n<=0 || d<=0 || w<=0 || h<=0) return false;
    int64_t width=((int64_t)w*n+d/2)/d;
    if (width>8192 || !wd_x_video_fit(g->window,(int)width,h,g->fit)) return false;
    api.gst_video_overlay_expose((GstVideoOverlay *)g->sink);
    if (g->verbose) fprintf(stderr,"GStreamer X11 video=%dx%d aspect=%d/%d\n",w,h,n,d);
    return true;
}

bool wd_gst_update(WdGst *g,bool *ready,uint64_t *duration)
{
    // Do not read the poll descriptor directly. Draining the bus also
    // consumes its notifications, so a held frame needs no periodic timer.
    bool ok=true;
    for (GstMessage *msg;ok && (msg=api.gst_bus_pop(g->bus));) {
        switch (GST_MESSAGE_TYPE(msg)) {
        case GST_MESSAGE_ERROR: {
            GError *err=nullptr;
            api.gst_message_parse_error(msg,&err,nullptr);
            if (err) {
                fprintf(stderr,"GStreamer: %s\n",err->message);
                api.g_error_free(err);
            }
            ok=false;
            break;
        }
        case GST_MESSAGE_EOS:
            ok=api.gst_element_seek_simple(g->play,GST_FORMAT_TIME,GST_SEEK_FLAG_FLUSH|GST_SEEK_FLAG_KEY_UNIT,0);
            if (g->verbose && ok) fputs("GStreamer loop\n",stderr);
            break;
        default: break;
        }
        api.gst_mini_object_unref((GstMiniObject *)msg);
    }
    if (!ok || *ready) return ok;
    GstState state;
    GstStateChangeReturn change=api.gst_element_get_state(g->play,&state,nullptr,0);
    if (change==GST_STATE_CHANGE_FAILURE) return false;
    if (change!=GST_STATE_CHANGE_SUCCESS || state!=GST_STATE_PAUSED) return true;
    gint64 ns=0;
    if (api.gst_element_query_duration(g->play,GST_FORMAT_TIME,&ns) && ns>0)
        *duration=(uint64_t)ns/GST_MSECOND;
    if (g->start_ms) {
        uint64_t ms=g->start_ms;
        g->start_ms=0;
        if (ms<*duration && wd_gst_seek(g,ms)) return true;
    }
    if (!scale(g)) return false;
    *ready=true;
    return true;
}

bool wd_gst_pause(WdGst *g,bool paused)
{
    return api.gst_element_set_state(g->play,paused ? GST_STATE_PAUSED : GST_STATE_PLAYING)
           !=GST_STATE_CHANGE_FAILURE;
}

bool wd_gst_seek(WdGst *g,uint64_t position)
{
    return g && position<WD_DAY && api.gst_element_seek_simple(g->play,GST_FORMAT_TIME,
           GST_SEEK_FLAG_FLUSH|GST_SEEK_FLAG_ACCURATE,(gint64)position*GST_MSECOND);
}

void wd_gst_volume(WdGst *g,unsigned level,unsigned gain)
{
    if (!g->sound) {
        if (level && g->verbose) fputs("GStreamer: no autoaudiosink. Playing without sound.\n",stderr);
        return;
    }
    unsigned flags=level ? g->flags|AUDIO : g->flags&~(unsigned)AUDIO;
    if (!level) api.g_object_set(g->play,"mute",TRUE,nullptr);
    if (flags!=g->flags) {
        api.g_object_set(g->play,"flags",flags,nullptr);
        g->flags=flags;
    }
    if (level) api.g_object_set(g->play,"volume",level*gain/(100.*UINT16_MAX),"mute",FALSE,nullptr);
}

void wd_gst_close(WdGst *g)
{
    if (!g) return;
    if (g->play) api.gst_element_set_state(g->play,GST_STATE_NULL);
    if (g->bus) api.gst_object_unref(g->bus);
    if (g->play) api.gst_object_unref(g->play);
    if (g->sink) api.gst_object_unref(g->sink);
    if (g->window) wd_x_drop(g->window);
    free(g);
}

#else

WdGst *wd_gst_open(const WdOptions *o,int i,unsigned long layer,uint64_t start_ms)
{
    (void)o; (void)i; (void)layer; (void)start_ms;
    return nullptr;
}

int wd_gst_fd(const WdGst *g) { (void)g; return -1; }
uint64_t wd_gst_position(WdGst *g) { (void)g; return 0; }
bool wd_gst_update(WdGst *g,bool *ready,uint64_t *duration)
{
    (void)g; (void)ready; (void)duration;
    return false;
}
bool wd_gst_pause(WdGst *g,bool pause) { (void)g; (void)pause; return false; }
bool wd_gst_seek(WdGst *g,uint64_t position) { (void)g; (void)position; return false; }
void wd_gst_volume(WdGst *g,unsigned level,unsigned gain) { (void)g; (void)level; (void)gain; }
void wd_gst_close(WdGst *g) { (void)g; }

#endif
