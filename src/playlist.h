#pragma once
#include "core.h"

enum { WD_STEPS=512, WD_DAY=86400000, WD_DEFAULT_SECONDS=60 };
// Optional desktop events supplement the timed modes. Portable players can
// ignore the comment in a plan and use its ordinary loop timing.
typedef enum { WD_TIMED, WD_ON_SIGNIN, WD_ON_THEME, WD_TRIGGER_COUNT } WdTrigger;
typedef enum { WD_LOOP, WD_SHUFFLE, WD_ONCE, WD_DAILY, WD_ORDER_COUNT } WdOrder;

typedef struct {
    int64_t asset;
    unsigned seconds; // 0 uses the natural duration of a video or the photo default.
    unsigned minute;  // Local time of day, used in daily mode only.
    WdFit fit;
} WdStep;

typedef struct {
    WdOrder mode;
    unsigned count, cursor;
    uint32_t seed;
    uint16_t order[WD_STEPS];
} WdSequence;

// Clocks are supplied by the platform. This module never reads a clock, creates
// a thread, allocates memory or spins while waiting for the next slide.
typedef struct {
    uint64_t deadline, left, late;
    bool running;
} WdTimer;

// The outgoing layer remains opaque. After preroll, use weight for the
// new layer and its audio, and WD_UNITY - weight for outgoing audio only.
typedef struct {
    WdTimer end;
    unsigned span;
    bool started;
} WdBlend;

bool wd_sequence(WdSequence *s,unsigned count,WdOrder mode,uint32_t seed,int start);
int wd_current(const WdSequence *s);
bool wd_advance(WdSequence *s,int direction);
uint64_t wd_step_ms(unsigned seconds,bool video,uint64_t media_ms);
bool wd_steps_valid(const WdStep *steps,unsigned count,WdOrder mode);
int wd_schedule(const WdStep *steps,unsigned count,unsigned local_ms,unsigned *until);
void wd_timer_set(WdTimer *timer,uint64_t delay);
bool wd_timer_due(WdTimer *timer,uint64_t now,bool active);
uint64_t wd_timer_left(const WdTimer *timer,uint64_t now);
uint64_t wd_timer_overrun(const WdTimer *timer,const WdSequence *cursor,uint64_t now);
unsigned wd_fade_span(unsigned request_ms,uint64_t outgoing_ms,uint64_t incoming_ms);
unsigned wd_fade_lead(unsigned request_ms,uint64_t outgoing_ms);
unsigned wd_preroll_budget(unsigned previous,uint64_t prepared_ms);
void wd_blend_plan(WdBlend *mix,unsigned request_ms,uint64_t outgoing_ms,uint64_t left,uint64_t now);
void wd_blend_limit(WdBlend *mix,uint64_t incoming_ms);
unsigned wd_blend_lag(const WdBlend *mix,uint64_t now,uint64_t prepared);
void wd_blend_allow_late(WdBlend *mix,uint64_t now,bool outgoing_photo);
int wd_blend_wait(const WdBlend *mix,uint64_t now);
bool wd_blend_start(WdBlend *mix,uint64_t now);
unsigned wd_blend_weight(const WdBlend *mix,uint64_t now);

// Elapsed time while rendering was suspended. An explicit pause stops
// accumulation but retains the elapsed portion until the next visible frame.
typedef struct {
    uint64_t since, elapsed;
    bool running;
} WdHidden;

typedef struct {
    WdSequence at;
    uint64_t position_ms, duration, left;
    int incoming;
    unsigned span, intro_ms;
    bool ended;
} WdMoment;

void wd_hidden_clock(WdHidden *clock,uint64_t now,bool hidden);
uint64_t wd_media_after(uint64_t position_ms,uint64_t elapsed_ms,uint64_t media_ms);
// Unplayed natural durations come from catalog metadata. Media duration zero
// means a still. The cursor is copied, never advanced speculatively in place.
bool wd_follow(WdMoment *result,const WdStep *steps,const uint64_t *media,const WdSequence *cursor,
               uint64_t position_ms,uint64_t left_ms,uint64_t elapsed_ms,
               unsigned fade_ms,unsigned local_ms);
