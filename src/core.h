#pragma once

#if !defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L
#error ISO C23 required
#endif
#include <stddef.h>
#include <stdint.h>

enum { WD_MAX_OUTPUTS = 8, WD_PATH = 32768, WD_DISPLAY = 256,
       WD_TITLE = 520, WD_UNLOAD_DEFAULT = 30, WD_UNLOAD_MAX = 3600, WD_RETRY_MS = 5000 };
enum { WD_FADE_DEFAULT = 5000, WD_FADE_MAX = 10000, WD_FADE_MANUAL = 300,
       WD_PREROLL_MS = 750, WD_UNITY = 65536 };
typedef enum { WD_PHOTO, WD_VIDEO } WdKind;
typedef enum { WD_UPDATE_ASK, WD_UPDATE_AUTO, WD_UPDATE_MANUAL, WD_UPDATE_COUNT } WdUpdateMode;
typedef enum { WD_SOUND_OFF, WD_SOUND_OPENING, WD_SOUND_PLAYING, WD_SOUND_MISSING, WD_SOUND_ERROR } WdSound;
typedef enum { WD_GPU_DISPLAY, WD_GPU_POWER, WD_GPU_SPEED } WdGpuMode;
typedef enum { WD_COVER, WD_CONTAIN, WD_STRETCH, WD_CENTER, WD_FIT_COUNT } WdFit;
typedef enum { WD_SINGLE, WD_DUPLICATE, WD_SPAN } WdLayout;
typedef enum { WD_AUTO, WD_PAUSE, WD_UNLOAD } WdManual;
typedef enum { WD_BALANCE, WD_ECO, WD_GAME, WD_CUSTOM } WdPreset;
typedef enum { WD_RUN, WD_HOLD, WD_RELEASE } WdAction;
typedef enum {
    WD_OK, WD_EMPTY, WD_OFFLINE, WD_SESSION, WD_FORCED, WD_GAME_ACTIVE,
    WD_MANUAL, WD_POWER, WD_COVERED, WD_FAILURE, WD_STARTING, WD_APPLICATION
} WdReason;
typedef enum { WD_RULE_DEFAULT, WD_RULE_CONTINUE, WD_RULE_PAUSE, WD_RULE_UNLOAD,
               WD_RULE_MUTE, WD_RULE_COUNT } WdReaction;

typedef struct { int x, y, w, h; } WdRect;
typedef struct { WdRect source, target; } WdBlit;
typedef struct {
    WdPreset preset;
    int fps;
    bool pause_covered, pause_battery, autostart;
    WdGpuMode gpu;
    bool sound;
    unsigned volume, speaker;
    unsigned unload_seconds; // Zero disables timed release during automatic pauses.
    unsigned fade_ms;
    WdUpdateMode updates;
    bool sync_hidden;
} WdSettings;
typedef struct {
    WdKind kind;
    WdManual manual;
    bool assigned, online, locked, covered, battery, saver, fullscreen;
    WdSettings prefs;
    WdReaction rule;
} WdFacts;
typedef struct {
    WdAction action;
    WdReason reason;
    uint64_t deadline;
} WdDecision;

WdBlit wd_fit(int w, int h, int W, int H, WdFit fit);
WdRect wd_layout_bounds(const WdRect *panels, unsigned count);
WdBlit wd_viewport(int w, int h, WdFit fit, WdRect canvas, WdRect panel);
WdRect wd_unrotate(int width,int height,WdRect visible,unsigned clockwise);
bool wd_covers(WdRect window, WdRect area);
enum { WD_MAX_OCCLUDERS = 128 };
bool wd_covers_many(const WdRect *windows,unsigned count,WdRect area);
WdDecision wd_decide(const WdFacts *f, uint64_t now_ms, uint64_t prior_deadline);
WdSettings wd_defaults(void);
bool wd_fps_valid(int fps);
int wd_limit(WdSettings prefs);
bool wd_valid_bitmap(unsigned w, unsigned h);
typedef struct { int64_t next; int fps; } WdCadence;
bool wd_frame_due(int64_t pts,int fps,WdCadence *clock);
void wd_pcm_gain(int16_t *out,const int16_t *in,size_t samples,unsigned volume);
unsigned wd_weight(uint64_t elapsed,uint64_t duration);
void wd_pcm_ramp(int16_t *out,const int16_t *in,unsigned frames,unsigned channels,
                 unsigned volume,unsigned first,unsigned after);
