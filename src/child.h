#pragma once
#include "image.h"

enum { WD_CHANNEL_VERSION=0x57440005, WD_READY_MS=12000 };
typedef enum { WD_MODE_DESKTOP, WD_MODE_PROBE, WD_MODE_TEST, WD_MODE_PREVIEW } WdHostMode;
typedef enum { WD_STAGE, WD_SHOW, WD_FREEZE, WD_STOP } WdControl;
typedef enum { WD_LOADING, WD_PREPARED, WD_PLAYING, WD_FROZEN, WD_FAILED, WD_FINISHED } WdState;

typedef struct {
    unsigned version;
    WdHostMode mode;
    HWND parent;
    WdRect bounds;
    WdFit fit;
    COLORREF matte;
    WdGpuMode gpu;
    unsigned vendor, device;
    // Private parent/child channel. Only the producer writes each field.
    volatile LONG control, fps, volume;
    volatile LONG sound, sound_error;
    alignas(8) volatile LONG64 audio_frames;
    volatile LONG state, result;
    volatile LONG64 frames, requests, last_pts, first_us;
    WdSource source;
} WdChannel;
static_assert(offsetof(WdChannel,frames)%8==0 && offsetof(WdChannel,audio_frames)%8==0);

typedef struct {
    WdChannel *shared;
    HANDLE process, control, status;
    uint64_t started;
} WdChild;

typedef struct {
    WdHostMode mode;
    HWND parent;
    WdRect bounds;
    WdFit fit;
    COLORREF matte;
    int fps;
    WdGpuMode gpu;
} WdLaunch;

HANDLE wd_job(void);
bool wd_spawn(const WCHAR *name, const WCHAR *args, HANDLE job, HANDLE *handles, DWORD count,
              HANDLE *process);
HRESULT wd_child_open(WdChild *child, HANDLE job, const WdSource *source, WdLaunch options);
void wd_child_volume(WdChild *child,unsigned volume);
void wd_child_control(WdChild *child, WdControl command, int fps);
void wd_child_close(WdChild *child, bool wait);
HRESULT wd_probe_source(HANDLE job, WdSource *source, WdPoster *poster, HANDLE cancel);
