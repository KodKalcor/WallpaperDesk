#include "child.h"
#include "desktop.h"
#ifdef WD_VIDEO_HOST
#include "video.h"
#include "audio.h"
#include "scale_job.h"
#ifdef WD_CLOCK_TEST
#include "clock_gfx.h"
#endif
#endif
#include <shellapi.h>
#include <stdlib.h>

typedef struct {
    WdImage pixels;
    WdDesktop desktop;
    HWND hwnd;
    bool *exit;
    bool shown;
} Panel;

typedef struct {
    WdChannel *ch;
    HANDLE control, status;
    Panel views[WD_MAX_OUTPUTS];
    WdRect canvas;
    unsigned active, attached;
    bool closed, shown;
#ifdef WD_VIDEO_HOST
    WdVideo *video;
    WdAudio *audio;
    HANDLE timer;
    int64_t origin, paused_at, pts, catch_until, retry_after;
    unsigned missed;
    WdCadence cadence;
    WdTimings *timings;
    WdSubmitTime cost;
    int64_t requested, delivered, received, read_time;
    bool reading, armed, seeking;
    uint64_t seek_until;
#endif
} Host;

static void report(Host *p,WdState state,HRESULT result)
{
    InterlockedExchange(&p->ch->result,result);
    InterlockedExchange(&p->ch->state,state);
    SetEvent(p->status);
}

static LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    Panel *p=(Panel *)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE:
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW *)lp)->lpCreateParams);
        return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATEANDEAT;
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        if (p && p->pixels.pixels) {
            WdRect r={0,0,p->pixels.w,p->pixels.h};
            wd_image_paint(dc,&p->pixels,r,r);
        }
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_DESTROY:
        if (p && p->exit) *p->exit=true;
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static HRESULT load_probe(Host *p,HANDLE file)
{
    WdChannel *ch=p->ch;
#ifdef WD_VIDEO_HOST
    HRESULT hr=wd_video_thumbnail(file,&ch->source,&p->views[0].pixels);
#else
    HRESULT hr=wd_image_read(file,&ch->source,&p->views[0].pixels,0,0,WD_CONTAIN,RGB(20,25,34),true);
#endif
    if (SUCCEEDED(hr)) hr=wd_poster_write(&p->views[0].pixels,(WdPoster *)(ch+1));
    return hr;
}

static const WCHAR canvas_class[]=L"WallpaperDesk.Canvas";

static void close_panel(Host *p,unsigned i)
{
    Panel *view=&p->views[i];
#ifdef WD_VIDEO_HOST
    wd_video_detach(p->video,i);
#endif
    view->exit=nullptr;
    if (view->hwnd && IsWindow(view->hwnd)) DestroyWindow(view->hwnd);
    wd_image_free(&view->pixels);
    *view=(Panel){};
    p->attached&=~(1u<<i);
}

static HRESULT open_panel(Host *p,unsigned i,HANDLE file)
{
    Panel *view=&p->views[i];
    WdChannel *ch=p->ch;
    WdRect area=ch->group.panels[i];
    WdRect canvas=ch->group.mode==WD_SPAN ? p->canvas : area;
    view->exit=&p->closed;
    if (ch->mode==WD_MODE_PREVIEW) {
        if (!IsWindow(ch->parent)) return WD_E_DESKTOP;
        view->hwnd=CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,canvas_class,WD_ID,
                 WS_CHILD|WS_DISABLED,0,0,area.w,area.h,ch->parent,nullptr,GetModuleHandleW(nullptr),view);
    } else {
        WdDesktop *target=ch->mode==WD_MODE_DESKTOP ? &view->desktop : nullptr;
        view->hwnd=wd_window(target,canvas_class,area,view,ch->translucent);
    }
    if (!view->hwnd) return WD_E_DESKTOP;
#ifdef WD_VIDEO_HOST
    (void)file;
    HRESULT hr=wd_video_panel(p->video,i,view->hwnd,canvas,area,ch->fit,ch->matte);
#else
    HRESULT hr=wd_image_panel(file,&ch->source,&view->pixels,canvas,area,ch->fit,ch->matte);
#endif
    if (FAILED(hr)) return hr;
    p->attached|=1u<<i;
    return S_OK;
}

static HRESULT route_panels(Host *p,HANDLE file,unsigned active,unsigned retain)
{
    if ((active&~retain) || (retain&~p->ch->group.mask)) return E_INVALIDARG;
    unsigned change=(p->attached&~retain)|(active&~p->attached);
    if (change) {
        for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) {
            if (!(change&(1u<<i))) continue;
            if (!(retain&(1u<<i))) close_panel(p,i);
            else {
                HRESULT hr=open_panel(p,i,file);
                if (FAILED(hr)) return hr;
            }
        }
        InterlockedExchange(&p->ch->attached,(LONG)p->attached);
    }
    p->active=active;
    return S_OK;
}

static HRESULT reveal_panels(Host *p,unsigned mask)
{
    for (unsigned i=0;mask;i++,mask>>=1) {
        if (!(mask&1)) continue;
        Panel *view=&p->views[i];
        if (view->shown) continue;
        WdDesktop *target=p->ch->mode==WD_MODE_DESKTOP ? &view->desktop : nullptr;
        if (p->ch->translucent &&
            !SetLayeredWindowAttributes(view->hwnd,0,(BYTE)p->ch->opacity,LWA_ALPHA))
            return WD_E_DESKTOP;
        if (!wd_reveal(view->hwnd,target)) return WD_E_DESKTOP;
        if (p->ch->mode==WD_MODE_PREVIEW) ShowWindow(view->hwnd,SW_SHOWNOACTIVATE);
#ifndef WD_VIDEO_HOST
        RedrawWindow(view->hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOERASE);
#endif
        view->shown=true;
    }
    return S_OK;
}

// Only the upper layer changes opacity. The lower window keeps playing at
// full opacity, so the desktop never shines through the middle of a blend.
static HRESULT opacity(Host *p,DWORD *delay)
{
    WdChannel *ch=p->ch;
    *delay=INFINITE;
    if (!ch->translucent) return S_OK;
    uint64_t envelope=(uint64_t)InterlockedCompareExchange64(&ch->envelope,0,0);
    unsigned gain=envelope&WD_GAIN_IN ? wd_channel_gain(envelope,wd_clock()) : WD_UNITY;
    if (gain<WD_UNITY && !(envelope&WD_GAIN_HOLD)) *delay=16;
    LONG alpha=(LONG)((gain*255u+WD_UNITY/2)/WD_UNITY);
    if (ch->opacity==alpha) return S_OK;
    for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) {
        Panel *v=&p->views[i];
        if (!v->shown) continue;
        if (!SetLayeredWindowAttributes(v->hwnd,0,(BYTE)alpha,LWA_ALPHA)) return WD_E_DESKTOP;
        if (ch->mode==WD_MODE_TEST) {
            BYTE actual=0;
            DWORD flags=0;
            if (!GetLayeredWindowAttributes(v->hwnd,nullptr,&actual,&flags) ||
                !(flags&LWA_ALPHA) || actual!=alpha) return WD_E_DESKTOP;
        }
    }
    InterlockedExchange(&ch->opacity,alpha);
    if (p->shown && alpha==255) SetEvent(p->status);
    return S_OK;
}

static void count_frame(Host *p,unsigned mask)
{
#ifdef WD_VIDEO_HOST
    if (p->timings && (!p->shown || p->seeking))
        InterlockedExchange64(&p->timings->first_shown_ms,(int64_t)wd_clock_ms());
#endif
#ifdef WD_CLOCK_TEST
    wd_clock_publish(p->timings,!p->shown || p->seeking);
#endif
    InterlockedIncrement64(&p->ch->frames);
    for (unsigned i=0;mask;i++,mask>>=1) if (mask&1)
        InterlockedIncrement64(&p->ch->displayed[i]);
}

#ifdef WD_VIDEO_HOST
static HRESULT read_frame(Host *p)
{
    if (p->timings) p->requested=wd_clock();
    HRESULT hr=wd_video_request(p->video);
    if (SUCCEEDED(hr)) {
        InterlockedIncrement64(&p->ch->requests);
        p->reading=true;
    }
    return hr;
}

static HRESULT first_video(Host *p,HANDLE file)
{
    WdChannel *ch=p->ch;
    WdGpuInfo info;
    RECT rect=wd_native(ch->bounds);
    HMONITOR output=ch->mode==WD_MODE_DESKTOP ? MonitorFromRect(&rect,MONITOR_DEFAULTTONEAREST) :
        ch->mode==WD_MODE_PREVIEW ? MonitorFromWindow(ch->parent,MONITOR_DEFAULTTONEAREST) : nullptr;
    HRESULT hr=wd_video_open_on(&p->video,file,&ch->source,ch->gpu,output,&info);
    if (SUCCEEDED(hr)) {
        ch->vendor=info.vendor;
        ch->device=info.device;
        ch->codec=info.codec;
    }
    if (FAILED(hr)) return hr;
    if (ch->mode==WD_MODE_TEST) {
        p->timings=(WdTimings *)(ch+1);
        wd_video_trace(p->video,&p->cost);
    }
    hr=route_panels(p,file,p->active,p->active);
    if (FAILED(hr)) return hr;
    // Device setup can take hundreds of milliseconds. Resolve the visible
    // instant *after* opening the decoder and swap chains. A regular pause
    // has no running origin and restores exactly the saved frame.
    int64_t resume=ch->resume_at;
    int64_t now=(int64_t)wd_clock_ms(),base=ch->media_origin_ms;
    int64_t duration=ch->source.duration/WD_MS_100NS;
    if (base && now>=base && duration>0) {
        resume=(now-base)%duration*WD_MS_100NS;
        p->origin=now*WD_MS_100NS-resume;
    }
    if (resume>0 && resume<ch->source.duration) {
        hr=wd_video_resume(p->video,resume);
        if (FAILED(hr)) return hr;
    }
    unsigned skipped=0;
    do {
        hr=read_frame(p);
        if (FAILED(hr)) return hr;
        HANDLE events[]={wd_video_event(p->video),p->control};
        if (WaitForMultipleObjects(2,events,FALSE,6000)!=WAIT_OBJECT_0) return WD_E_TIMEOUT;
        p->reading=false;
        hr=wd_video_take(p->video,&p->pts);
        if (FAILED(hr)) return hr;
        if (hr==S_OK && p->origin && skipped<12 &&
            p->origin+wd_video_frame_end(p->video)<=wd_clock()) {
            ++skipped;
            hr=S_FALSE;
        }
    } while (hr==S_FALSE);
    p->timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    if (!p->timer) p->timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
    if (!p->timer) return E_OUTOFMEMORY;
    return wd_video_present(p->video,p->active);
}

static void record_interval(Host *p,int64_t started,int64_t due,bool timer)
{
    WdTimings *t=p->timings;
    int64_t now=wd_clock(), elapsed=now-t->previous, epoch=wd_video_epoch(p->video);
    int64_t ms=(elapsed+9999)/10000;
    size_t i=ms<=0 ? 0 : (size_t)(ms>250 ? 251 : ms);
    t->intervals[i]++;
    if (elapsed>t->longest) t->longest=elapsed;
    // The sample can arrive while the preceding frame waits for its deadline.
    // Count only dispatch time during which the player could consume it.
    int64_t available=p->delivered>t->previous ? p->delivered : t->previous;
    WdFrameTrace trace={.at=now,.gap=elapsed,.pts=p->pts,.loop=t->epoch!=epoch,
        .read=p->read_time,.ready_late=p->delivered-due,.wake=p->received-available,
        .timer_late=timer ? started-due : 0,.submit=now-started,.blit=p->cost.blit,.swap=p->cost.swap};
    const int64_t threshold=5*WD_MS_100NS;
    if (trace.ready_late>threshold) t->reader_late++;
    if (trace.wake>threshold) t->dispatch_late++;
    if (trace.timer_late>threshold) t->timer_late++;
    if (trace.submit>threshold) t->submit_slow++;
    if (trace.blit>threshold) t->blit_slow++;
    if (trace.swap>threshold) t->swap_slow++;
    for (unsigned j=0;j<WD_LEN(t->slowest) && trace.gap;j++) {
        if (trace.gap<=t->slowest[j].gap) continue;
        WdFrameTrace previous=t->slowest[j];
        t->slowest[j]=trace;
        trace=previous;
    }
    if (t->epoch!=epoch) {
        t->loops++;
        if (elapsed>t->longest_loop) t->longest_loop=elapsed;
        t->epoch=epoch;
    }
    t->previous=now;
}

static HRESULT advance(Host *p)
{
    HRESULT hr;
    if (!p->armed && p->reading) {
        p->reading=false;
        if (p->timings) {
            p->delivered=wd_video_delivered(p->video);
            p->received=wd_clock();
            p->read_time=p->delivered-p->requested;
        }
        hr=wd_video_take(p->video,&p->pts);
        if (FAILED(hr)) return hr;
        if (hr==S_FALSE) return read_frame(p);
        int fps=p->cadence.fps;
        if (p->seeking) {
#ifdef WD_CLOCK_TEST
            wd_clock_slow_seek(p->timings);
#endif
            // Until the first current sample arrives, retain the previous
            // surface. Seeking does not stop the playlist clock.
            int64_t target=InterlockedCompareExchange64(&p->ch->media_origin_ms,0,0)*WD_MS_100NS;
            int64_t latest=wd_clock()-p->pts;
            p->origin=target<latest ? target : latest;
            p->cadence=(WdCadence){};
            if (p->timings) p->timings->previous=0;
        }
        if (!wd_frame_due(p->pts,fps,&p->cadence)) return read_frame(p);
        // Decode at most one frame ahead. While the timer is armed, do not
        // consume the read event or request another sample.
        if ((p->ch->control&255)==WD_SHOW) {
            hr=read_frame(p);
            if (FAILED(hr)) return hr;
        }
    }
    int64_t now=wd_clock(), due_at=p->origin+p->pts, wait=due_at-now;
    if (wait>0) {
        LARGE_INTEGER due={.QuadPart=-wait};
        if (!SetWaitableTimer(p->timer,&due,0,nullptr,nullptr,FALSE)) return E_FAIL;
        p->armed=true;
        return S_OK;
    }
    bool timer=p->armed;
    p->armed=false;
    if (p->seeking && (p->ch->control&255)!=WD_SHOW) return S_OK;
    // A stalled callback can deliver a surface after its entire display
    // interval. The next read is already in flight. Drop only the obsolete
    // presentation, keeping the original clock shared with sound and fades.
    if (wait<=-WD_SECOND/60 && p->reading && p->cadence.fps>0 && wait<=-WD_SECOND/p->cadence.fps &&
        p->origin+wd_video_frame_end(p->video)<=now) {
        // Skip a long run of expired frames in one jump, including when
        // opening a resident movie took longer than a short loop. A held
        // variable-rate frame remains valid until its next timestamp.
        int64_t threshold=p->seeking ? WD_SECOND/3 : WD_SECOND;
        if (wait < -threshold && now>=p->retry_after && (p->ch->control&255)==WD_SHOW &&
            wd_video_catch_up(p->video,now-p->origin,p->ch->source.duration)) {
            p->retry_after=now+3*WD_SECOND;
            p->missed=0;
            return S_OK;
        }
        // Ordinary playback always makes progress in bounded bursts.
        // A reveal has its own wall-clock deadline (seek_until). Do not
        // signal WD_PLAYING or start sound on an obsolete first picture
        // merely because the normal 70 ms burst budget expired.
        if (!p->missed) p->catch_until=now+70*WD_MS_100NS;
        if (p->seeking || (now<p->catch_until && p->missed<64)) {
            ++p->missed;
            if (p->timings) ++p->timings->expired;
            return S_OK;
        }
    }
    p->missed=0;
    if (wait < -2*WD_SECOND && !p->seeking) {
        p->origin=now-p->pts;
        if (p->timings) ++p->timings->rebased;
    }
    hr=reveal_panels(p,p->active);
    if (FAILED(hr)) return hr;
    hr=wd_video_present(p->video,p->active);
    if (FAILED(hr)) return hr;
    if (p->timings) record_interval(p,now,due_at,timer);
    count_frame(p,p->active);
    InterlockedExchange64(&p->ch->last_pts,p->pts);
    int64_t position=wd_video_position(p->video);
    if (p->seeking) {
        InterlockedExchange64(&p->ch->first_position,position);
        p->seeking=false;
    }
    InterlockedExchange64(&p->ch->position,position);
    return S_OK;
}
#endif

static HRESULT run(Host *p,HANDLE file,int64_t started)
{
    WdChannel *ch=p->ch;
    WNDCLASSEXW wc={.cbSize=sizeof(wc),.lpfnWndProc=window_proc,.hInstance=GetModuleHandleW(nullptr),
                     .lpszClassName=canvas_class};
    if (!RegisterClassExW(&wc)) return WD_E_DESKTOP;
    WdRect rects[WD_MAX_OUTPUTS];
    unsigned count=0;
    for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) if (ch->group.mask&(1u<<i))
        rects[count++]=ch->group.panels[i];
    p->canvas=wd_layout_bounds(rects,count);
    p->active=((unsigned)ch->control>>8)&255;
    if (!p->canvas.w || !p->active || (p->active&~ch->group.mask) ||
        (unsigned)ch->group.mode>WD_SPAN || ch->group.mask>=(1u<<WD_MAX_OUTPUTS)) return E_INVALIDARG;
#ifdef WD_VIDEO_HOST
    HRESULT hr=first_video(p,file);
#else
    HRESULT hr=route_panels(p,file,p->active,p->active);
#endif
    if (FAILED(hr)) return hr;
    int64_t ready=wd_clock();
    InterlockedExchange64(&ch->first_us,(ready-started)/10);
    InterlockedExchange64(&ch->prepared_ms,ready/WD_MS_100NS);
    report(p,WD_PREPARED,S_OK);
    // A command may have arrived while opening the file. The control
    // word is authoritative even if the wait consumed its wake-up.
    if ((ch->control&255)!=WD_STAGE) SetEvent(p->control);
#ifdef WD_VIDEO_HOST
    if (ch->volume && (ch->control&255)==WD_STAGE)
        wd_audio_update(&p->audio,file,ch,p->status,0,WD_AUDIO_PREPARE);
#endif
    WdControl current=WD_STAGE;
    unsigned previous=0;
    DWORD delay=INFINITE;
    while (!p->closed) {
        HANDLE events[2]={p->control};
        DWORD n=1;
        DWORD wait=delay;
#ifdef WD_VIDEO_HOST
        if (current==WD_SHOW) events[n++]=p->armed ? p->timer : wd_video_event(p->video);
        if (current==WD_SHOW && p->seeking) {
            uint64_t now=GetTickCount64();
            if (now>=p->seek_until) return WD_E_TIMEOUT;
            if (wait>p->seek_until-now) wait=(DWORD)(p->seek_until-now);
        }
#endif
        DWORD result=MsgWaitForMultipleObjectsEx(n,events,wait,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_FAILED) return E_FAIL;
        if (result==WAIT_OBJECT_0+n) {
            MSG msg;
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.message==WM_QUIT) return WD_E_DESKTOP;
                DispatchMessageW(&msg);
            }
            continue;
        }
        unsigned route=(unsigned)ch->control;
        WdControl command=(WdControl)(route&255);
        if (command==WD_STOP) {
#ifdef WD_VIDEO_HOST
            if (p->timings) p->timings->shutdown[0]=wd_clock();
#endif
            return S_OK;
        }
#ifdef WD_VIDEO_HOST
        if (command==WD_STAGE && (p->audio || ch->sound!=WD_SOUND_ERROR))
            wd_audio_update(&p->audio,file,ch,p->status,0,WD_AUDIO_PREPARE);
#endif
        if (command!=WD_SHOW && command!=WD_FREEZE) continue;
        if (ch->translucent && (delay!=INFINITE || result==WAIT_OBJECT_0 || !p->shown)) {
            hr=opacity(p,&delay);
            if (FAILED(hr)) return hr;
            if (command==WD_FREEZE) delay=INFINITE;
        }
        if (result==WAIT_TIMEOUT) continue;
        unsigned active=(route>>8)&255, retain=(route>>16)&255;
        if (command==WD_SHOW && !active) return E_INVALIDARG;
        if (route!=previous) {
            unsigned before=p->attached;
            hr=route_panels(p,file,active,retain);
            if (FAILED(hr)) return hr;
#ifndef WD_VIDEO_HOST
            unsigned newly_visible=p->shown ? active&~before : active;
            if (newly_visible) {
                hr=reveal_panels(p,newly_visible);
                if (FAILED(hr)) return hr;
                count_frame(p,newly_visible);
            }
#else
            (void)before;
#endif
            previous=route;
        }
#ifdef WD_VIDEO_HOST
        LONG delayed_seek=0;
        if (!p->shown && active) {
            // A cover may have crossed the start of a prepared transition,
            // or a companion may have finished well before the lower layer.
            // Do not reveal the stale preroll surface or start its audio.
            int64_t instant=wd_clock(),duration=ch->source.duration/WD_MS_100NS;
            if (ch->seek_ms_plus_one>0) delayed_seek=InterlockedExchange(&ch->seek_ms_plus_one,0);
            else if (p->origin && ch->media_origin_ms && duration>0 &&
                     instant>p->origin+wd_video_frame_end(p->video)+25*WD_MS_100NS) {
                int64_t ms=instant/WD_MS_100NS;
                int64_t target=(ms-ch->media_origin_ms)%duration;
                if (target>=0 && target<=3600000) {
                    InterlockedExchange64(&ch->media_origin_ms,ms-target);
                    delayed_seek=(LONG)target+1;
                }
            }
            if (delayed_seek>0) {
                p->paused_at=instant;
                p->shown=true;
            }
        }
#endif
        if (!p->shown && active) {
#ifdef WD_VIDEO_HOST
            hr=reveal_panels(p,active);
            if (FAILED(hr)) return hr;
            hr=wd_video_present(p->video,active);
            if (FAILED(hr)) return hr;
            p->paused_at=wd_clock();
            int64_t latest=p->paused_at-p->pts;
            if (!p->origin && p->pts==0) {
                // A prepared incoming layer was held at frame zero. Its
                // motion, opacity and sound share the scheduled origin,
                // including the short delay before the first presentation.
                uint64_t env=(uint64_t)InterlockedCompareExchange64(&ch->envelope,0,0);
                if ((env&(WD_GAIN_IN|WD_GAIN_HOLD))==WD_GAIN_IN)
                    p->origin=(int64_t)(env>>16)*1000;
            }
            if (!p->origin || p->origin>latest || latest-p->origin>WD_SECOND/4)
                p->origin=latest;
            ch->first_position=wd_video_position(p->video);
            InterlockedExchange64(&ch->position,ch->first_position);
            InterlockedExchange64(&ch->last_pts,p->pts);
            count_frame(p,active);
#endif
            p->shown=true;
        }
#ifdef WD_VIDEO_HOST
        if (command==WD_FREEZE) {
            // A control write can race a completed read between wait and dispatch.
            if (result==WAIT_OBJECT_0+1 && !p->armed && p->reading) SetEvent(wd_video_event(p->video));
            if (current==WD_SHOW) {
                p->paused_at=wd_clock();
                p->missed=0;
                if (p->armed) CancelWaitableTimer(p->timer);
            }
        } else {
            int fps=(int)(route>>24);
            if (!wd_fps_valid(fps)) return E_INVALIDARG;
            bool keep_time=false;
            if (current!=WD_SHOW) {
                LONG seek=delayed_seek ? delayed_seek : InterlockedExchange(&ch->seek_ms_plus_one,0);
                keep_time=seek==-1;
                if (seek>0) {
                    if (p->armed) CancelWaitableTimer(p->timer);
                    p->armed=false;
                    hr=wd_video_jump(p->video,(int64_t)(seek-1)*WD_MS_100NS);
                    if (FAILED(hr)) return hr;
                    p->seeking=true;
                    p->retry_after=0;
                }
                if (p->seeking) p->seek_until=GetTickCount64()+WD_READY_MS;
            }
            if (p->cadence.fps!=fps) wd_frame_due(p->pts,fps,&p->cadence);
            if (current!=WD_SHOW) {
                if (!keep_time) p->origin+=wd_clock()-p->paused_at;
                if (!p->seeking) InterlockedExchange64(&ch->media_origin_ms,p->origin/WD_MS_100NS);
                if (ch->mode==WD_MODE_TEST) ((WdTimings *)(ch+1))->previous=wd_clock();
                if (p->armed) hr=advance(p);
            } else if (result==WAIT_OBJECT_0+1) hr=advance(p);
            // A pause/resume pair can coalesce into one control event.
            if (SUCCEEDED(hr) && !p->reading && !p->armed && (ch->control&255)==WD_SHOW)
                hr=read_frame(p);
            if (FAILED(hr)) return hr;
        }
        if ((current!=command || result==WAIT_OBJECT_0 || ch->volume) &&
            (p->audio || ch->sound!=WD_SOUND_ERROR))
            wd_audio_update(&p->audio,file,ch,p->status,p->origin+wd_video_epoch(p->video),
                            command!=WD_SHOW ? WD_AUDIO_DROP : p->seeking ? WD_AUDIO_PREPARE : WD_AUDIO_PLAY);
        if (command==WD_SHOW && p->seeking) {
            if (current!=command) report(p,WD_SEEKING,S_OK);
            current=command;
            continue;
        }
#endif
        if (current!=command || ch->state==WD_SEEKING) {
            current=command;
            report(p,command==WD_SHOW ? WD_PLAYING : WD_FROZEN,S_OK);
        }
    }
    return WD_E_DESKTOP;
}

static HRESULT play(Host *p,int64_t started)
{
    WdChannel *ch=p->ch;
    if (!wd_fps_valid((int)((unsigned)ch->control>>24)) || (unsigned)ch->mode>WD_MODE_PREVIEW ||
        (unsigned)ch->gpu>WD_GPU_SPEED || (unsigned)ch->fit>=WD_FIT_COUNT || ch->source.path[WD_PATH-1]!=0) return E_INVALIDARG;
    HANDLE file;
    HRESULT hr=wd_source_file(&ch->source,&file);
    // A thumbnailer or an editor may hold a file exclusively for a
    // fraction of the preload window. Keep this one host, allow STOP
    // throughout the wait and check the full file identity on every try.
    // Scans, imports and UI previews must never pay this retry budget.
    if (hr==WD_E_BUSY && (ch->mode==WD_MODE_DESKTOP || ch->mode==WD_MODE_TEST)) {
        static const DWORD waits[]={10,20,40,80,120,160};
        for (size_t i=0;i<WD_LEN(waits) && hr==WD_E_BUSY;i++) {
            if (ch->mode==WD_MODE_TEST) InterlockedIncrement(&((WdTimings *)(ch+1))->open_waits);
            DWORD result=WaitForSingleObject(p->control,waits[i]);
            if (result==WAIT_FAILED) return E_FAIL;
            if ((ch->control&255)==WD_STOP) return S_OK;
            hr=wd_source_file(&ch->source,&file);
        }
    }
    if (FAILED(hr)) return hr;
    if (ch->mode==WD_MODE_PROBE) hr=load_probe(p,file);
    else hr=run(p,file,started);
#ifdef WD_VIDEO_HOST
    wd_audio_close(p->audio);
#endif
    CloseHandle(file);
    return hr;
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE prior,PWSTR cmd,int show)
{
    (void)instance; (void)prior; (void)cmd; (void)show;
    wd_initialize();
    int64_t started=wd_clock();
    int argc;
    WCHAR **args=CommandLineToArgvW(GetCommandLineW(),&argc);
#ifdef WD_VIDEO_HOST
    if (args && argc==3 && !wcscmp(args[1],L"--upscale")) {
        int rc=wd_encode_worker(args[2]);
        LocalFree(args);
        return rc;
    }
#endif
    if (!args || argc!=5 || wcscmp(args[1],L"--channel")) return 2;
    HANDLE map=(HANDLE)(uintptr_t)wcstoull(args[2],nullptr,10);
    Host p={.control=(HANDLE)(uintptr_t)wcstoull(args[3],nullptr,10),
            .status=(HANDLE)(uintptr_t)wcstoull(args[4],nullptr,10)};
    LocalFree(args);
    p.ch=MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,0);
    CloseHandle(map);
    MEMORY_BASIC_INFORMATION memory;
    if (!p.ch || !VirtualQuery(p.ch,&memory,sizeof(memory)) || memory.RegionSize<sizeof(WdChannel) ||
        p.ch->version!=WD_CHANNEL_VERSION || memory.RegionSize<wd_channel_size(p.ch->mode)) return 3;
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    bool init=SUCCEEDED(hr);
    if (init) hr=play(&p,started);
    report(&p,FAILED(hr) ? WD_FAILED : WD_FINISHED,hr);
#ifdef WD_VIDEO_HOST
    if (p.timer) CloseHandle(p.timer);
    int64_t *shutdown=p.timings ? p.timings->shutdown : nullptr;
    if (shutdown) shutdown[1]=wd_clock();
#endif
    for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) close_panel(&p,i);
#ifdef WD_VIDEO_HOST
    if (shutdown) shutdown[2]=wd_clock();
    wd_video_close_timed(p.video,shutdown ? shutdown+3 : nullptr);
#endif
    CloseHandle(p.control);
    CloseHandle(p.status);
    if (init) CoUninitialize();
#ifdef WD_VIDEO_HOST
    if (shutdown) shutdown[7]=wd_clock();
#endif
    UnmapViewOfFile(p.ch);
    return FAILED(hr);
}
