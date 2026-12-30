#pragma once
#include "playlist.h"

// The platform owns the media handles. The deck refers to them by array index.
// Negative results are instructions, nonnegative results are frames to prepare.
enum { WD_STAY=-1, WD_NO_MEDIA=-2 };

// The first four choices are the timed orders. A sign-in directive is
// preserved across edits even on platforms without a desktop session.
enum { WD_PRESET_THEME=WD_ORDER_COUNT, WD_PRESET_SIGNIN, WD_PRESET_COUNT };

typedef struct {
    WdStep steps[WD_STEPS];
    WdSequence sequence;
    WdTimer timer;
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
int wd_deck_delay(const WdDeck *deck,uint64_t now,unsigned fade_ms);
int wd_deck_cue(WdDeck *deck,WdBlend *mix,uint64_t now,unsigned local_ms,unsigned fade_ms);
uint64_t wd_deck_duration(const WdDeck *deck,bool video,uint64_t media_ms);
void wd_deck_accept(WdDeck *deck,bool video,uint64_t media_ms,uint64_t now,unsigned local_ms,
                    unsigned played_ms);
