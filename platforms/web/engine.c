#include "plan.h"
#include <stdlib.h>
#include <string.h>

// The browser owns Files, decoders, timers and UI. C23 owns validation,
// selection, elapsed time, the daily clock and portable document parsing.
// No clock, file, network, codec or JavaScript imports in the Wasm module.
#define API(name) __attribute__((export_name(#name)))
static WdDeck draft,playing;
static WdPlan incoming;
static char *text;
static unsigned size;

static uint64_t millis(double ms)
{
    return ms>=0 && ms<=9007199254740991.0 ? (uint64_t)ms : 0;
}

API(reset) void web_reset(void) { wd_deck_reset(&draft); }

API(add) int web_add(unsigned seconds,unsigned minute,int fit)
{
    return wd_deck_add(&draft,seconds,minute,(WdFit)fit);
}

API(valid) int web_valid(int mode)
{
    return wd_steps_valid(draft.steps,draft.count,wd_preset_order(mode));
}

API(start) int web_start(int mode,unsigned seed,int index,unsigned local,int dark)
{
    draft.dark=dark!=0;
    int first=wd_deck_start(&draft,mode,seed,index,local);
    if (first>=0) playing=draft;
    return first;
}

API(appearance) void web_appearance(int dark) { playing.dark=dark!=0; }

API(ready) void web_ready(int video,unsigned duration,double now,unsigned local)
{
    wd_deck_ready(&playing,video!=0,duration,millis(now),local);
}

API(move) int web_move(int direction) { return wd_deck_move(&playing,direction); }
API(skip) int web_skip(void) { return wd_deck_skip(&playing); }
API(stop) void web_stop(void) { wd_deck_reset(&playing); }
API(wait) int web_wait(double now) { return wd_deck_wait(&playing,millis(now)); }

API(tick) int web_tick(double now,unsigned local,int active)
{
    return wd_deck_tick(&playing,millis(now),local,active!=0);
}

API(release) void web_release(void)
{
    wd_plan_release(&incoming);
    free(text);
    text=nullptr;
    size=0;
}

API(buffer) char *web_buffer(unsigned bytes)
{
    web_release();
    if (!bytes || bytes>WD_PLAN_LIMIT) return nullptr;
    text=malloc(bytes+1);
    if (text) {
        size=bytes;
        text[size]=0;
    }
    return text;
}

API(parse) unsigned web_parse(void)
{
    if (!text || memchr(text,0,size) || !wd_plan_parse(&incoming,text)) {
        web_release();
        return 0;
    }
    free(text);
    text=nullptr;
    size=0;
    return incoming.deck.count;
}

API(mode) int web_mode(void) { return wd_plan_preset(&incoming); }
API(path) const char *web_path(unsigned i)
{
    return i<incoming.deck.count ? incoming.paths[i] : nullptr;
}

API(field) int web_field(unsigned i,unsigned field)
{
    if (i>=incoming.deck.count) return -1;
    const WdStep *step=&incoming.deck.steps[i];
    if (field==0) return (int)step->seconds;
    if (field==1) return (int)step->minute;
    return field==2 ? (int)step->fit : -1;
}
