#pragma once
#include "playlist.h"

// The platform owns the media handles. The deck refers to them by array index.
// Negative results are instructions, nonnegative results are frames to prepare.
enum { WD_STAY=-1, WD_NO_MEDIA=-2 };

// The first four choices are the timed orders. A sign-in directive is
// preserved across edits even on platforms without a desktop session.
enum { WD_PRESET_THEME=WD_ORDER_COUNT, WD_PRESET_SIGNIN, WD_PRESET_COUNT };

// Time on the outgoing scene. Media backends round the last displayed
// timestamp to a frame, so it cannot serve as a clock across many pauses.
typedef struct {
    uint64_t position_ms, since;
    bool running;
} WdPlayhead;

typedef struct {
    WdStep steps[WD_STEPS];
    WdSequence sequence;
    WdTimer timer;
    WdPlayhead playhead;
    uint64_t duration;
    unsigned count, attempts;
    int scheduled, direction;
    bool prepared, finished;
    bool themed, dark; // Set dark before start and on system appearance changes.
} WdDeck;

void wd_deck_reset(WdDeck *deck);
bool wd_deck_add(WdDeck *deck,unsigned seconds,unsigned minute,WdFit fit);
WdOrder wd_preset_order(int preset);
int wd_deck_start(WdDeck *deck,int preset,uint32_t seed,int start,unsigned local_ms);
int wd_deck_move(WdDeck *deck,int direction);
int wd_deck_skip(WdDeck *deck);
int wd_deck_tick(WdDeck *deck,uint64_t now,unsigned local_ms,bool active);
void wd_deck_ready(WdDeck *deck,bool video,uint64_t media_ms,uint64_t now,unsigned local_ms);
int wd_deck_wait(const WdDeck *deck,uint64_t now);
uint64_t wd_deck_position(const WdDeck *deck,uint64_t now);
int wd_deck_delay(const WdDeck *deck,uint64_t now,unsigned fade_ms);
int wd_deck_cue(WdDeck *deck,WdBlend *mix,uint64_t now,unsigned local_ms,unsigned fade_ms);
uint64_t wd_deck_duration(const WdDeck *deck,bool video,uint64_t media_ms);
void wd_deck_accept(WdDeck *deck,bool video,uint64_t media_ms,uint64_t now,unsigned local_ms,
                    unsigned played_ms);

// A prepared deck has exactly one current scene. While the next one is
// opening, retain just enough state to cancel without reshuffling the deck
// or losing the old deadline. The platform owns both sets of media handles.
typedef struct {
    WdSequence origin;
    WdTimer clock;
    WdBlend blend;
    uint64_t media_ms;
    int scheduled, direction;
    bool active, early, primed, video, finished;
} WdTransition;

int wd_transition_tick(WdTransition *t,WdDeck *d,uint64_t now,unsigned local_ms,
                       bool active,unsigned fade_ms);
int wd_transition_move(WdTransition *t,WdDeck *d,uint64_t now,int direction,unsigned fade_ms);
void wd_transition_ready(WdTransition *t,const WdDeck *d,uint64_t now,bool video,
                         uint64_t media_ms,bool outgoing_photo);
int wd_transition_delay(const WdTransition *t,const WdDeck *d,uint64_t now,unsigned fade_ms);
int wd_transition_weight(WdTransition *t,uint64_t now);
void wd_transition_commit(WdTransition *t,WdDeck *d,uint64_t now,unsigned local_ms);
void wd_transition_cancel(WdTransition *t,WdDeck *d);
int wd_transition_skip(WdTransition *t,WdDeck *d,uint64_t now);

// Call after a tick with active=false. On success both clocks remain frozen
// until the platform restores the returned playheads and ticks active=true.
// The front is already accepted. If incoming>=0, call wd_transition_ready
// for the second layer as usual. Durations are indexed by playlist entry.
bool wd_transition_follow(WdTransition *t,WdDeck *d,const uint64_t *media,
                          uint64_t position_ms,uint64_t elapsed_ms,unsigned fade_ms,
                          unsigned local_ms,WdMoment *result);

// Keep the clock advancing through initial decoder setup. Recheck just
// before presentation. A new automatic hide during setup joins both gaps.
// Clear the resume record on presentation, cancellation or explicit navigation.
typedef struct {
    WdHidden clock;
    unsigned pass;
} WdResume;

void wd_resume_hold(WdResume *r,uint64_t now,bool count);
bool wd_resume_step(WdResume *r,WdTransition *t,WdDeck *d,const uint64_t *media,
                    uint64_t now,unsigned fade_ms,unsigned local_ms,WdMoment *result);

// A step can loop a short movie for longer than the entire fade. Keep
// intro_ms as the age of the blend, and seek inside the file separately.
// With unknown metadata the player can refine this after opening the file.
static inline unsigned wd_incoming_position(const WdMoment *m,const uint64_t *media)
{
    if (m->incoming<0 || (unsigned)m->incoming>=m->at.count) return 0;
    uint64_t length=media[m->incoming];
    return length ? (unsigned)(m->intro_ms%length) : m->intro_ms;
}
