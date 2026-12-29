#pragma once
#include "playlist.h"

// The platform owns the media handles. The deck refers to them by array index.
// Negative results are instructions, nonnegative results are frames to prepare.
enum { WD_STAY=-1, WD_NO_MEDIA=-2 };

typedef struct {
    WdStep steps[WD_STEPS];
    WdSequence sequence;
    WdTimer timer;
    unsigned count, attempts;
    int scheduled, direction;
    bool prepared, finished;
} WdDeck;

void wd_deck_reset(WdDeck *deck);
bool wd_deck_add(WdDeck *deck,unsigned seconds,unsigned minute,WdFit fit);
int wd_deck_start(WdDeck *deck,WdOrder mode,uint32_t seed,int start,unsigned local_ms);
int wd_deck_move(WdDeck *deck,int direction);
int wd_deck_skip(WdDeck *deck);
int wd_deck_tick(WdDeck *deck,uint64_t now,unsigned local_ms,bool active);
void wd_deck_ready(WdDeck *deck,bool video,uint64_t media_ms,uint64_t now,unsigned local_ms);
int wd_deck_wait(const WdDeck *deck,uint64_t now);
