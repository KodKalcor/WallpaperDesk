#pragma once
#include "image.h"

enum { WD_CHANNEL_VERSION=0x57440010, WD_READY_MS=12000 };
typedef enum { WD_MODE_DESKTOP, WD_MODE_PROBE, WD_MODE_TEST, WD_MODE_PREVIEW } WdHostMode;
typedef enum { WD_STAGE, WD_SHOW, WD_FREEZE, WD_STOP } WdControl;
typedef enum { WD_LOADING, WD_PREPARED, WD_PLAYING, WD_FROZEN, WD_SEEKING, WD_FAILED, WD_FINISHED } WdState;

typedef struct {
    WdLayout mode;
    unsigned mask;
    WdRect panels[WD_MAX_OUTPUTS];
} WdGroup;

// One atomic update prevents a frame reaching an output between two commands.
static_assert(WD_MAX_OUTPUTS<=8);
static inline LONG wd_route(WdControl cmd,unsigned active,unsigned retain,int fps)
{
    return (LONG)((unsigned)cmd|(active<<8)|(retain<<16)|((unsigned)fps<<24));
}

// One atomic word shared by the compositor and WASAPI worker. QPC uses the
// same time base in both processes. Store either the common start or, on
// pause, the frozen elapsed time in units of 100 microseconds.
enum { WD_GAIN_IN=0x4000, WD_GAIN_HOLD=0x8000, WD_GAIN_SPAN=0x3fff };
static_assert(WD_FADE_MAX<=0x3fff);
static inline uint64_t wd_envelope(int64_t at,unsigned span,bool incoming,bool held)
{
    if (!span || span>WD_FADE_MAX) return 0;
    return ((uint64_t)(at>0 ? at/1000 : 0)<<16) | span |
           (incoming ? WD_GAIN_IN : 0) | (held ? WD_GAIN_HOLD : 0);
}

static inline unsigned wd_channel_gain(uint64_t envelope,int64_t at)
{
    if (!envelope) return WD_UNITY;
    int64_t mark=(int64_t)(envelope>>16)*1000;
    int64_t elapsed=envelope&WD_GAIN_HOLD ? mark : at-mark;
    unsigned gain=wd_weight(elapsed>0 ? (uint64_t)elapsed : 0,(envelope&WD_GAIN_SPAN)*WD_MS_100NS);
    return envelope&WD_GAIN_IN ? gain : WD_UNITY-gain;
}

typedef struct {
    unsigned version;
    WdHostMode mode;
    HWND parent;
    WdRect bounds;
    WdFit fit;
    COLORREF matte;
    WdGpuMode gpu;
    WdGroup group;
    unsigned vendor, device;
    WdCodec codec;
    // Private parent/child channel. Only the producer writes each field.
    volatile LONG control, volume, attached;
    // Queued while frozen or staged, consumed by SHOW. Zero holds the old
    // frame, -1 keeps the original time base, positives request a seek.
    volatile LONG seek_ms_plus_one;
    volatile LONG sound, sound_error;
    bool translucent;
    volatile LONG opacity, gain;
    alignas(8) volatile LONG64 envelope;
    alignas(8) volatile LONG64 audio_frames;
    volatile LONG state, result;
    volatile LONG64 frames, requests, last_pts, first_us;
    // QPC time when the host finished preparing, independent of how late
    // the controller receives the event.
    alignas(8) volatile LONG64 prepared_ms;
    volatile LONG64 position;
    int64_t resume_at;
    alignas(8) volatile LONG64 first_position;
    // QPC milliseconds for media time zero. The controller may supply an
    // initial value on launch or rebase the clock while the host is frozen.
    alignas(8) volatile LONG64 media_origin_ms;
    volatile LONG64 displayed[WD_MAX_OUTPUTS];
    WdSource source;
} WdChannel;
static_assert(offsetof(WdChannel,frames)%8==0 && offsetof(WdChannel,audio_frames)%8==0);

// Only the hidden test host uses the timing payload after the channel.
// Bucket n records intervals in (n-1,n] ms. The last bucket is overflow.
typedef struct {
    int64_t at, gap, pts, read, ready_late, wake, timer_late, submit, blit, swap;
    unsigned loop;
} WdFrameTrace;

typedef struct {
    uint32_t intervals[252], loops;
    volatile LONG open_waits;
    int64_t previous, epoch, longest, longest_loop;
    WdFrameTrace slowest[8];
    uint32_t reader_late, dispatch_late, timer_late, submit_slow, blit_slow, swap_slow, rebased, expired;
    // Test path only. Timestamp each shutdown boundary so a slow driver
    // teardown can be distinguished from delayed event delivery.
    int64_t shutdown[8];
    alignas(8) volatile LONG64 first_shown_ms;
#ifdef WD_CLOCK_TEST
    // Test binaries only. Pair each visible marker with its own QPC time.
    alignas(8) volatile LONG64 picture,first_picture;
    alignas(8) volatile LONG64 recovered_picture;
    alignas(8) volatile LONG64 decoder_ms,decoder_closed_ms,endpoint_ms,first_audio_ms;
    volatile LONG stall_ms,seek_stall_ms;
#endif
} WdTimings;
static_assert(sizeof(WdChannel)%alignof(WdTimings)==0);

static inline DWORD wd_channel_size(WdHostMode mode)
{
    return sizeof(WdChannel)+(mode==WD_MODE_PROBE ? sizeof(WdPoster) :
                              mode==WD_MODE_TEST ? sizeof(WdTimings) : 0u);
}

typedef struct {
    WdChannel *shared;
    HANDLE process, control, status;
    uint64_t started, prepared;
} WdChild;

typedef struct {
    WdHostMode mode;
    HWND parent;
    WdRect bounds;
    WdFit fit;
    COLORREF matte;
    int fps;
    WdGpuMode gpu;
    WdGroup group;
    unsigned active;
    int64_t resume_at, media_origin_ms;
    bool translucent;
} WdLaunch;

HANDLE wd_job(void);
bool wd_spawn(const WCHAR *name, const WCHAR *args, HANDLE job, HANDLE *handles, DWORD count,
              HANDLE *process);
bool wd_spawn_path(const WCHAR *path,const WCHAR *args,HANDLE job,HANDLE *handles,DWORD count,HANDLE *process);
HRESULT wd_child_open(WdChild *child, HANDLE job, const WdSource *source, WdLaunch options);
void wd_child_volume(WdChild *child,unsigned volume);
void wd_child_envelope(WdChild *child,uint64_t envelope);
void wd_child_control(WdChild *child, WdControl command, int fps);
bool wd_child_seek(WdChild *child,uint64_t milliseconds,int64_t clock_ms);
void wd_child_keep_time(WdChild *child);
void wd_child_route(WdChild *child,unsigned active,unsigned retain,int fps);
void wd_child_close(WdChild *child, bool wait);
HRESULT wd_probe_source(HANDLE job, WdSource *source, WdPoster *poster, HANDLE cancel);
