#pragma once
#include "image.h"
#include "gpu.h"

typedef struct WdVideo WdVideo;
HRESULT wd_video_open(WdVideo **out, HANDLE file, WdSource *source);
HRESULT wd_video_open_on(WdVideo **out,HANDLE file,WdSource *source,
                         WdGpuMode mode,HMONITOR monitor,WdGpuInfo *info);
HRESULT wd_video_target(WdVideo *v, HWND window, int width, int height, WdFit fit, COLORREF bg);
HRESULT wd_video_panel(WdVideo *v,unsigned index,HWND window,WdRect canvas,WdRect panel,
                       WdFit fit,COLORREF bg);
void wd_video_detach(WdVideo *v,unsigned index);
HRESULT wd_video_present(WdVideo *v,unsigned mask);
HRESULT wd_video_capture(WdVideo *v,unsigned index,WdImage *image);
int64_t wd_video_epoch(const WdVideo *v);
int64_t wd_video_position(const WdVideo *v);
int64_t wd_video_frame_end(const WdVideo *v);
HRESULT wd_video_resume(WdVideo *v,int64_t position);
HRESULT wd_video_jump(WdVideo *v,int64_t position);
bool wd_video_catch_up(WdVideo *v,int64_t elapsed,int64_t duration);
HANDLE wd_video_event(WdVideo *v);
typedef struct { int64_t blit, swap; } WdSubmitTime;
void wd_video_trace(WdVideo *v,WdSubmitTime *cost);
int64_t wd_video_delivered(const WdVideo *v);
HRESULT wd_video_request(WdVideo *v);
HRESULT wd_video_take(WdVideo *v, int64_t *pts);
HRESULT wd_video_draw(WdVideo *v);
HRESULT wd_video_snapshot(WdVideo *v, WdImage *image);
HRESULT wd_video_thumbnail(HANDLE file, WdSource *source, WdImage *image);
void wd_video_close(WdVideo *v);
void wd_video_close_timed(WdVideo *v,int64_t *marks);
