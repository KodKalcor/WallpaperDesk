#include "child.h"
#include "desktop.h"
#ifdef WD_VIDEO_HOST
#include "video.h"
#include "audio.h"
#endif
#include <shellapi.h>
#include <stdlib.h>

typedef struct {
    WdChannel *ch;
    HANDLE control, status;
    WdImage pixels;
    WdDesktop desktop;
    HWND hwnd;
    bool closed, shown;
#ifdef WD_VIDEO_HOST
    WdVideo *video;
    WdAudio *audio;
    HANDLE timer;
    int64_t origin, paused_at, pts, deadline;
    int fps;
    bool reading, armed;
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
    Host *p=(Host *)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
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
        if (p) p->closed=true;
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static HRESULT load_probe(Host *p,HANDLE file)
{
    WdChannel *ch=p->ch;
#ifdef WD_VIDEO_HOST
    HRESULT hr=wd_video_thumbnail(file,&ch->source,&p->pixels);
#else
    HRESULT hr=wd_image_read(file,&ch->source,&p->pixels,0,0,WD_CONTAIN,RGB(20,25,34),true);
#endif
    if (SUCCEEDED(hr)) hr=wd_poster_write(&p->pixels,(WdPoster *)(ch+1));
    return hr;
}

#ifdef WD_VIDEO_HOST
static HRESULT read_frame(Host *p)
{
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
    }
    if (FAILED(hr)) return hr;
    hr=wd_video_target(p->video,p->hwnd,ch->bounds.w,ch->bounds.h,ch->fit,ch->matte);
    if (FAILED(hr)) return hr;
    do {
        hr=read_frame(p);
        if (FAILED(hr)) return hr;
        HANDLE events[]={wd_video_event(p->video),p->control};
        if (WaitForMultipleObjects(2,events,FALSE,6000)!=WAIT_OBJECT_0) return WD_E_TIMEOUT;
        p->reading=false;
        hr=wd_video_take(p->video,&p->pts);
        if (FAILED(hr)) return hr;
    } while (hr==S_FALSE);
    p->timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    if (!p->timer) p->timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
    if (!p->timer) return E_OUTOFMEMORY;
    return wd_video_draw(p->video);
}

static void record_interval(Host *p)
{
    WdTimings *t=(WdTimings *)(p->ch+1);
    int64_t now=wd_clock(), elapsed=now-t->previous, epoch=wd_video_epoch(p->video);
    int64_t ms=(elapsed+9999)/10000;
    size_t i=ms<=0 ? 0 : (size_t)(ms>250 ? 251 : ms);
    t->intervals[i]++;
    if (elapsed>t->longest) t->longest=elapsed;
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
    if (p->reading) {
        p->reading=false;
        hr=wd_video_take(p->video,&p->pts);
        if (FAILED(hr)) return hr;
        if (hr==S_FALSE || !wd_frame_due(p->pts,p->fps,&p->deadline)) return read_frame(p);
    }
    int64_t now=wd_clock(), wait=p->origin+p->pts-now;
    if (wait>0) {
        LARGE_INTEGER due={.QuadPart=-wait};
        if (!SetWaitableTimer(p->timer,&due,0,nullptr,nullptr,FALSE)) return E_FAIL;
        p->armed=true;
        return S_OK;
    }
    if (wait < -WD_SECOND/4) p->origin=now-p->pts;
    p->armed=false;
    hr=wd_video_draw(p->video);
    if (FAILED(hr)) return hr;
    if (p->ch->mode==WD_MODE_TEST) record_interval(p);
    InterlockedIncrement64(&p->ch->frames);
    InterlockedExchange64(&p->ch->last_pts,p->pts);
    return p->ch->control==WD_SHOW ? read_frame(p) : S_OK;
}
#endif

static HRESULT run(Host *p,HANDLE file,int64_t started)
{
    WdChannel *ch=p->ch;
    WdDesktop *target=ch->mode==WD_MODE_DESKTOP ? &p->desktop : nullptr;
    WNDCLASSEXW wc={.cbSize=sizeof(wc),.lpfnWndProc=window_proc,.hInstance=GetModuleHandleW(nullptr),
                     .lpszClassName=L"WallpaperDesk.Canvas"};
    if (!RegisterClassExW(&wc)) return WD_E_DESKTOP;
    if (ch->mode==WD_MODE_PREVIEW) {
        if (!IsWindow(ch->parent)) return WD_E_DESKTOP;
        p->hwnd=CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,wc.lpszClassName,WD_ID,
                 WS_CHILD|WS_DISABLED,0,0,ch->bounds.w,ch->bounds.h,ch->parent,nullptr,wc.hInstance,p);
    } else p->hwnd=wd_window(target,wc.lpszClassName,ch->bounds,p);
    if (!p->hwnd) return WD_E_DESKTOP;
#ifdef WD_VIDEO_HOST
    HRESULT hr=first_video(p,file);
#else
    HRESULT hr=wd_image_read(file,&ch->source,&p->pixels,ch->bounds.w,ch->bounds.h,ch->fit,ch->matte,false);
#endif
    if (FAILED(hr)) return hr;
    InterlockedExchange64(&ch->first_us,(wd_clock()-started)/10);
    report(p,WD_PREPARED,S_OK);
    WdControl current=WD_STAGE;
    while (!p->closed) {
        HANDLE events[2]={p->control};
        DWORD n=1;
#ifdef WD_VIDEO_HOST
        if (current==WD_SHOW) events[n++]=p->reading ? wd_video_event(p->video) : p->timer;
#endif
        DWORD result=MsgWaitForMultipleObjectsEx(n,events,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_FAILED) return E_FAIL;
        if (result==WAIT_OBJECT_0+n) {
            MSG msg;
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.message==WM_QUIT) return WD_E_DESKTOP;
                DispatchMessageW(&msg);
            }
            continue;
        }
        WdControl command=(WdControl)ch->control;
        if (command==WD_STOP) return S_OK;
        if (command!=WD_SHOW && command!=WD_FREEZE) continue;
        if (!p->shown) {
            if (!wd_reveal(p->hwnd,target)) return WD_E_DESKTOP;
            if (ch->mode==WD_MODE_PREVIEW) ShowWindow(p->hwnd,SW_SHOWNOACTIVATE);
#ifdef WD_VIDEO_HOST
            hr=wd_video_draw(p->video);
            if (FAILED(hr)) return hr;
            p->origin=wd_clock();
            p->paused_at=p->origin;
#else
            RedrawWindow(p->hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOERASE);
#endif
            p->shown=true;
            InterlockedIncrement64(&ch->frames);
        }
#ifdef WD_VIDEO_HOST
        if (command==WD_FREEZE) {
            // A control write can race a completed read between wait and dispatch.
            if (result==WAIT_OBJECT_0+1 && p->reading) SetEvent(wd_video_event(p->video));
            if (current==WD_SHOW) {
                p->paused_at=wd_clock();
                if (p->armed) CancelWaitableTimer(p->timer);
            }
        } else {
            if (p->fps!=ch->fps) {
                p->fps=ch->fps;
                p->deadline=p->pts;
                wd_frame_due(p->pts,p->fps,&p->deadline);
            }
            if (current!=WD_SHOW) {
                p->origin+=wd_clock()-p->paused_at;
                if (ch->mode==WD_MODE_TEST) ((WdTimings *)(ch+1))->previous=wd_clock();
                if (p->armed) hr=advance(p);
                else if (!p->reading) hr=read_frame(p);
            } else if (result==WAIT_OBJECT_0+1) hr=advance(p);
            if (FAILED(hr)) return hr;
        }
        if ((current!=command || result==WAIT_OBJECT_0 || ch->volume) &&
            (p->audio || ch->sound!=WD_SOUND_ERROR))
            wd_audio_update(&p->audio,file,ch,p->status,p->origin+wd_video_epoch(p->video),command==WD_SHOW);
#endif
        if (current!=command) {
            current=command;
            report(p,command==WD_SHOW ? WD_PLAYING : WD_FROZEN,S_OK);
        }
    }
    return WD_E_DESKTOP;
}

static HRESULT play(Host *p,int64_t started)
{
    WdChannel *ch=p->ch;
    if (!wd_fps_valid(ch->fps) || (unsigned)ch->mode>WD_MODE_PREVIEW ||
        (unsigned)ch->gpu>WD_GPU_SPEED || (unsigned)ch->fit>=WD_FIT_COUNT || ch->source.path[WD_PATH-1]!=0) return E_INVALIDARG;
    HANDLE file;
    HRESULT hr=wd_source_file(&ch->source,&file);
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
    wd_video_close(p.video);
#endif
    if (p.hwnd && !p.closed) DestroyWindow(p.hwnd);
    wd_image_free(&p.pixels);
    UnmapViewOfFile(p.ch);
    CloseHandle(p.control);
    CloseHandle(p.status);
    if (init) CoUninitialize();
    return FAILED(hr);
}
