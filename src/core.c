#include "core.h"

static int ratio(int a, int b, int c)
{
    int v = (int)(((int64_t)a * b + c / 2) / c);
    return v > 0 ? v : 1;
}

static void center(int *x, int *n, int width)
{
    if (width < *n) {
        *x = (*n - width) / 2;
        *n = width;
    }
}

WdBlit wd_fit(int w, int h, int W, int H, WdFit fit)
{
    if (w <= 0 || h <= 0 || W <= 0 || H <= 0) return (WdBlit){};
    WdBlit out = {{0, 0, w, h}, {0, 0, W, H}};
    WdRect *src = &out.source, *dst = &out.target;
    bool wider = (int64_t)w * H > (int64_t)W * h;
    switch (fit) {
    case WD_COVER:
        if (wider) center(&src->x, &src->w, ratio(h, W, H));
        else center(&src->y, &src->h, ratio(w, H, W));
        break;
    case WD_CONTAIN:
        if (wider) center(&dst->y, &dst->h, ratio(W, h, w));
        else center(&dst->x, &dst->w, ratio(H, w, h));
        break;
    case WD_CENTER:
        center(&src->x, &src->w, W);
        center(&src->y, &src->h, H);
        center(&dst->x, &dst->w, w);
        center(&dst->y, &dst->h, h);
        break;
    default: break;
    }
    return out;
}

bool wd_covers(WdRect w, WdRect a)
{
    const int dx = 2;
    return w.w > 0 && w.h > 0 && a.w > 0 && a.h > 0 &&
           (int64_t)w.x <= (int64_t)a.x + dx && (int64_t)w.y <= (int64_t)a.y + dx &&
           (int64_t)w.x + w.w >= (int64_t)a.x + a.w - dx &&
           (int64_t)w.y + w.h >= (int64_t)a.y + a.h - dx;
}

WdSettings wd_defaults(void)
{
    return (WdSettings){.preset=WD_BALANCE,.fps=30,.pause_covered=true,.pause_battery=true,.volume=25};
}

bool wd_fps_valid(int fps)
{
    return fps == 15 || fps == 24 || fps == 30 || fps == 60;
}

int wd_limit(WdSettings s)
{
    if (s.preset == WD_ECO) return 15;
    return wd_fps_valid(s.fps) ? s.fps : 30;
}

WdDecision wd_decide(const WdFacts *f, uint64_t now, uint64_t deadline)
{
    const bool eco = f->prefs.preset == WD_ECO;
    if (!f->assigned) return (WdDecision){WD_RELEASE, WD_EMPTY, 0};
    if (!f->online) return (WdDecision){WD_RELEASE, WD_OFFLINE, 0};
    if (f->locked) return (WdDecision){WD_RELEASE, WD_SESSION, 0};
    if (f->manual == WD_UNLOAD) return (WdDecision){WD_RELEASE, WD_FORCED, 0};
    if (f->prefs.preset == WD_GAME && f->fullscreen)
        return (WdDecision){WD_RELEASE, WD_GAME_ACTIVE, 0};
    if (eco && f->battery) return (WdDecision){WD_RELEASE, WD_POWER, 0};
    bool power = f->saver || (f->battery && f->prefs.pause_battery);
    bool hidden = f->covered && f->prefs.pause_covered;
    if (f->kind == WD_VIDEO && (power || hidden)) {
        if (!deadline) deadline = now + WD_HOLD_MS;
        WdReason r = power ? WD_POWER : WD_COVERED;
        if ((eco && hidden) || now >= deadline)
            return (WdDecision){WD_RELEASE, r, deadline};
        return (WdDecision){WD_HOLD, f->manual == WD_PAUSE ? WD_MANUAL : r, deadline};
    }
    if (f->manual == WD_PAUSE) return (WdDecision){WD_HOLD, WD_MANUAL, 0};
    return (WdDecision){WD_RUN, WD_OK, 0};
}

bool wd_valid_bitmap(unsigned w, unsigned h)
{
    return w && h && w <= 8192 && h <= 8192 && (uint64_t)w * h <= 32000000u;
}

// PTS and deadlines are in 100 ns units. Preserve the cadence on 29.97 Hz media.
bool wd_frame_due(int64_t pts, int fps, int64_t *next)
{
    if (!wd_fps_valid(fps) || pts < 0 || pts > INT64_MAX - 10000000) return false;
    int64_t period = (10000000 + fps / 2) / fps;
    if (pts + 1000 < *next) return false;
    if (pts - *next >= period) *next = pts;
    *next += period;
    return true;
}

// Scale only our own signed 16-bit PCM. The system mixer and other apps are untouched.
void wd_pcm_gain(int16_t *out,const int16_t *in,size_t samples,unsigned volume)
{
    int gain=volume<=100 ? (int)volume : 0;
    for (size_t i=0;i<samples;i++) out[i]=(int16_t)((int)in[i]*gain/100);
}
