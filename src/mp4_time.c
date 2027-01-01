#include "mp4_time.h"
#include <string.h>

// The QuickTime/ISO BMFF track header is in the movie's time scale,
// including edits. Do not use the raw media duration or the AAC sample
// count to decide when to loop a picture. See docs/14-audio.md.
typedef struct {
    WdMp4Input input;
    unsigned budget;
} Reader;

typedef struct {
    uint64_t start,body,end;
    unsigned char type[4];
} Box;

static uint32_t u32(const unsigned char *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static uint64_t u64(const unsigned char *p)
{
    return (uint64_t)u32(p)<<32 | u32(p+4);
}

static bool field(Reader *r,Box box,uint64_t at,void *dst,size_t bytes)
{
    uint64_t n=box.end-box.body;
    if (!r->budget || at>n || bytes>n-at) return false;
    --r->budget;
    return r->input.read_at(r->input.context,box.body+at,dst,bytes);
}

static bool next(Reader *r,Box parent,Box *child)
{
    unsigned char h[8];
    uint64_t start=child->end ? child->end : parent.body;
    if (start<parent.body || !field(r,parent,start-parent.body,h,8)) return false;
    uint64_t size=u32(h),header=8;
    memcpy(child->type,h+4,4);
    if (size==1) {
        if (!field(r,parent,start-parent.body+8,h,8)) return false;
        size=u64(h);
        header=16;
    } else if (!size) size=parent.end-start;
    if (size<header || size>parent.end-start) return false;
    child->start=start;
    child->body=start+header;
    child->end=start+size;
    return true;
}

static bool is(Box box,const char *type)
{
    return !memcmp(box.type,type,4);
}

static bool find(Reader *r,Box parent,const char *type,Box *result)
{
    Box child={};
    while (next(r,parent,&child)) {
        if (is(child,type)) {
            *result=child;
            return true;
        }
    }
    return false;
}

// Only full boxes with the two defined timestamp layouts are accepted.
static uint32_t timescale(Reader *r,Box box)
{
    unsigned char v,b[4];
    if (!field(r,box,0,&v,1) || v>1 || !field(r,box,v ? 20 : 12,b,4)) return 0;
    return u32(b);
}

static uint64_t track_duration(Reader *r,Box box)
{
    unsigned char v,b[8];
    if (!field(r,box,0,&v,1) || v>1 || !field(r,box,v ? 28 : 20,b,v ? 8 : 4)) return 0;
    uint64_t duration=v ? u64(b) : u32(b);
    if (duration==(v ? UINT64_MAX : UINT32_MAX)) return 0;
    return duration;
}

typedef struct {
    Box moov,mvhd,video,audio;
    unsigned sounds;
} Tracks;

static bool tracks(Reader *r,Tracks *out)
{
    Box root={.end=r->input.length},top={},box={};
    if (!r->input.read_at || !next(r,root,&top) || !is(top,"ftyp")) return false;
    while (next(r,root,&top)) {
        if (is(top,"moof")) return false;
        if (is(top,"moov")) {
            if (out->moov.end) return false;
            out->moov=top;
        }
    }
    if (top.end!=root.end || !out->moov.end) return false;
    Box moov=out->moov;
    while (next(r,moov,&box)) {
        if (is(box,"mvex")) return false; // Fragment timing is not in tkhd.
        if (is(box,"mvhd")) {
            if (out->mvhd.end) return false;
            out->mvhd=box;
        }
        if (!is(box,"trak")) continue;
        Box media,handler;
        unsigned char kind[4];
        if (!find(r,box,"mdia",&media) || !find(r,media,"hdlr",&handler) ||
            !field(r,handler,8,kind,4)) return false;
        if (!memcmp(kind,"vide",4)) {
            if (out->video.end) return false;
            out->video=box;
        } else if (!memcmp(kind,"soun",4)) {
            ++out->sounds;
            out->audio=box;
        }
    }
    return box.end==moov.end && out->mvhd.end && out->video.end;
}

int64_t wd_mp4_video_time(WdMp4Input input,int64_t movie_100ns)
{
    enum { SECOND=10000000 };
    Reader r={input,192};
    Tracks t={};
    Box tkhd;
    if (movie_100ns<=0 || !tracks(&r,&t) || !t.sounds ||
        !find(&r,t.video,"tkhd",&tkhd)) return movie_100ns;
    uint64_t scale=timescale(&r,t.mvhd),duration=track_duration(&r,tkhd);
    if (!scale || !duration || duration>3600*scale) return movie_100ns;
    // Divide first to avoid overflowing on a long movie with a large scale.
    int64_t ticks=(int64_t)((duration/scale)*SECOND+((duration%scale)*SECOND+scale/2)/scale);
    // Restrict correction to a short tail. Unknown formats, long edits and
    // implausible headers retain the platform's timing.
    if (ticks<SECOND/60 || ticks>=movie_100ns || movie_100ns-ticks>SECOND/3) return movie_100ns;
    return ticks;
}
