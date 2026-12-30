#include "core.h"
#include <limits.h>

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

// Desktop coordinates can be negative. A canvas is only a coordinate space,
// never a request to allocate a bitmap the size of the whole virtual desktop.
WdRect wd_layout_bounds(const WdRect *panels,unsigned count)
{
    if (!panels || !count || count>WD_MAX_OUTPUTS) return (WdRect){};
    int x=panels[0].x,y=panels[0].y;
    int64_t right=x,bottom=y;
    for (unsigned i=0;i<count;i++) {
        WdRect p=panels[i];
        if (!wd_valid_bitmap((unsigned)p.w,(unsigned)p.h)) return (WdRect){};
        if (p.x<x) x=p.x;
        if (p.y<y) y=p.y;
        if ((int64_t)p.x+p.w>right) right=(int64_t)p.x+p.w;
        if ((int64_t)p.y+p.h>bottom) bottom=(int64_t)p.y+p.h;
    }
    if (right>INT_MAX || bottom>INT_MAX || right-x>INT_MAX || bottom-y>INT_MAX)
        return (WdRect){};
    return (WdRect){x,y,(int)(right-x),(int)(bottom-y)};
}

// Project both edges, including any shared edge, with the same rounding rule.
// At extreme magnification a complete panel can fall inside one source pixel.
static bool section(int pos,int size,int *src,int *length,int *dst,int *span)
{
    int left=pos>*dst ? pos : *dst, right=pos+size;
    if (right>*dst+*span) right=*dst+*span;
    if (left>=right) return false;
    int from=*length,to=*span;
    int a=(int)(((int64_t)(left-*dst)*from+to/2)/to);
    int b=(int)(((int64_t)(right-*dst)*from+to/2)/to);
    if (a==*length) a--;
    *src+=a;
    *length=b>a ? b-a : 1;
    *dst=left-pos;
    *span=right-left;
    return true;
}

WdBlit wd_viewport(int w,int h,WdFit fit,WdRect canvas,WdRect panel)
{
    int64_t x=(int64_t)panel.x-canvas.x,y=(int64_t)panel.y-canvas.y;
    if (w<=0 || h<=0 || (unsigned)fit>=WD_FIT_COUNT ||
        panel.w<=0 || panel.h<=0 || x<0 || y<0 ||
        x+panel.w>canvas.w || y+panel.h>canvas.h) return (WdBlit){};
    WdBlit b=wd_fit(w,h,canvas.w,canvas.h,fit);
    WdRect *s=&b.source,*t=&b.target;
    if (!section((int)x,panel.w,&s->x,&s->w,&t->x,&t->w) ||
        !section((int)y,panel.h,&s->y,&s->h,&t->y,&t->h)) return (WdBlit){};
    return b;
}

WdRect wd_unrotate(int width,int height,WdRect r,unsigned clockwise)
{
    bool turn=clockwise==90 || clockwise==270;
    if (r.x<0 || r.y<0 || r.w<=0 || r.h<=0 ||
        (int64_t)r.x+r.w>(turn ? height : width) ||
        (int64_t)r.y+r.h>(turn ? width : height)) return (WdRect){};
    switch (clockwise) {
    case 0: return r;
    case 90: return (WdRect){r.y,height-r.x-r.w,r.h,r.w};
    case 180: return (WdRect){width-r.x-r.w,height-r.y-r.h,r.w,r.h};
    case 270: return (WdRect){width-r.y-r.h,r.x,r.h,r.w};
    default: return (WdRect){};
    }
}

bool wd_covers(WdRect w, WdRect a)
{
    const int dx = 2;
    return w.w > 0 && w.h > 0 && a.w > 0 && a.h > 0 &&
           (int64_t)w.x <= (int64_t)a.x + dx && (int64_t)w.y <= (int64_t)a.y + dx &&
           (int64_t)w.x + w.w >= (int64_t)a.x + a.w - dx &&
           (int64_t)w.y + w.h >= (int64_t)a.y + a.h - dx;
}

bool wd_covers_many(const WdRect *windows,unsigned count,WdRect area)
{
    if (!windows || !count || count>WD_MAX_OCCLUDERS || area.w<=0 || area.h<=0) return false;
    // Allow frame rounding only at the four outside edges, never between windows.
    int dx=area.w>4 ? 2 : 0,dy=area.h>4 ? 2 : 0;
    int width=area.w-2*dx,height=area.h-2*dy;
    typedef struct { int left,top,right,bottom; } Box;
    Box rows[WD_MAX_OCCLUDERS];
    unsigned n=0;
    for (unsigned i=0;i<count;i++) {
        WdRect w=windows[i];
        if (w.w<=0 || w.h<=0) continue;
        int64_t x=(int64_t)w.x-area.x-dx,y=(int64_t)w.y-area.y-dy;
        int64_t right=x+w.w,bottom=y+w.h;
        if (x>=width || y>=height || right<=0 || bottom<=0) continue;
        Box b={x<0 ? 0 : (int)x,y<0 ? 0 : (int)y,
               right>width ? width : (int)right,bottom>height ? height : (int)bottom};
        if (!b.left && !b.top && b.right==width && b.bottom==height) return true;
        unsigned j=n++;
        while (j && rows[j-1].top>b.top) {
            rows[j]=rows[j-1];
            j--;
        }
        rows[j]=b;
    }
    // Extend each covered column up to the nearest right edge we actually used.
    // At least one rectangle expires per step, even with overlapping windows.
    for (int x=0;x<width;) {
        int y=0,next=width;
        for (unsigned i=0;i<n && y<height;i++) {
            Box b=rows[i];
            if (b.top>y) return false;
            if (x<b.left || x>=b.right || y>=b.bottom) continue;
            y=b.bottom;
            if (b.right<next) next=b.right;
        }
        if (y<height) return false;
        x=next;
    }
    return true;
}

WdSettings wd_defaults(void)
{
    return (WdSettings){.preset=WD_BALANCE,.fps=30,.pause_covered=true,.pause_battery=true,
                        .volume=25,.unload_seconds=WD_UNLOAD_DEFAULT,
                        .fade_ms=WD_FADE_DEFAULT,.updates=WD_UPDATE_ASK,.sync_hidden=true};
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
    if (f->rule == WD_RULE_UNLOAD) return (WdDecision){WD_RELEASE, WD_APPLICATION, 0};
    bool power = f->saver || (f->battery && f->prefs.pause_battery);
    bool hidden = f->covered && f->prefs.pause_covered && f->rule != WD_RULE_CONTINUE;
    bool paused = f->rule == WD_RULE_PAUSE;
    if (f->kind == WD_VIDEO && eco && hidden)
        return (WdDecision){WD_RELEASE, power ? WD_POWER : paused ? WD_APPLICATION : WD_COVERED, 0};
    if (f->manual == WD_PAUSE) return (WdDecision){WD_HOLD, WD_MANUAL, 0};
    if (f->kind == WD_VIDEO && (power || hidden || paused)) {
        WdReason r = power ? WD_POWER : paused ? WD_APPLICATION : WD_COVERED;
        if (!f->prefs.unload_seconds) return (WdDecision){WD_HOLD, r, 0};
        if (!deadline) deadline = now + 1000ULL * f->prefs.unload_seconds;
        return (WdDecision){now >= deadline ? WD_RELEASE : WD_HOLD, r, deadline};
    }
    if (paused) return (WdDecision){WD_HOLD, WD_APPLICATION, 0};
    return (WdDecision){WD_RUN, WD_OK, 0};
}

bool wd_valid_bitmap(unsigned w, unsigned h)
{
    return w && h && w <= 8192 && h <= 8192 && (uint64_t)w * h <= 32000000u;
}

// Inputs are in 100 ns. Three internal ticks per input unit give an exact
// period at all supported frame limits, including 24 and 60. A container
// can round each timestamp to milliseconds. Allow that precision when
// deciding eligibility, but still present at the original timestamp.
bool wd_frame_due(int64_t pts,int fps,WdCadence *clock)
{
    if (!clock || !wd_fps_valid(fps) || pts<0 || pts>(INT64_MAX-30000000)/3) return false;
    int64_t now=pts*3,period=30000000/fps;
    if (clock->fps!=fps) *clock=(WdCadence){.next=now,.fps=fps};
    if (now+30000<clock->next) return false;
    if (now-clock->next>=period) clock->next=now;
    clock->next+=period;
    return true;
}

// Scale only our own signed 16-bit PCM. The system mixer and other apps are untouched.
void wd_pcm_gain(int16_t *out,const int16_t *in,size_t samples,unsigned volume)
{
    int gain=volume<=100 ? (int)volume : 0;
    for (size_t i=0;i<samples;i++) out[i]=(int16_t)((int)in[i]*gain/100);
}

// Fixed-point opacity and gain share the same envelope. Complementary linear
// gains keep even two identical full-scale tracks within the original peak.
unsigned wd_weight(uint64_t elapsed,uint64_t duration)
{
    if (elapsed>=duration) return WD_UNITY;
    if (duration>UINT64_MAX/WD_UNITY) {
        duration>>=16;
        elapsed>>=16;
    }
    return (unsigned)(elapsed*WD_UNITY/duration);
}

// 'after' is the weight of the first frame in the next buffer. Both channels
// in one stereo frame must receive the same gain, including at a packet seam.
void wd_pcm_ramp(int16_t *out,const int16_t *in,unsigned frames,unsigned channels,
                 unsigned volume,unsigned first,unsigned after)
{
    if (!frames || !channels || channels>2) return;
    if (volume>100 || first>WD_UNITY || after>WD_UNITY) volume=0;
    if (!volume || (first==WD_UNITY && after==WD_UNITY)) {
        wd_pcm_gain(out,in,(size_t)frames*channels,volume);
        return;
    }
    int64_t delta=(int64_t)after-first;
    for (unsigned i=0;i<frames;i++) {
        int64_t weight=(int64_t)first+delta*i/frames;
        int64_t gain=weight*volume;
        for (unsigned ch=0;ch<channels;ch++)
            *out++=(int16_t)((*in++)*gain/(100*WD_UNITY));
    }
}
