#include "mp4_time.h"
#include <stdlib.h>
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
    bool media,other;
} Tracks;

static bool tracks(Reader *r,Tracks *out)
{
    Box root={.end=r->input.length},top={},box={};
    if (!r->input.read_at || !next(r,root,&top) || !is(top,"ftyp")) return false;
    while (next(r,root,&top)) {
        if (is(top,"moof")) return false;
        if (is(top,"mdat")) out->media=true;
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
        } else out->other=true;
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

enum { AAC_SAMPLES=1024, MAX_TRAILER=16*1024*1024, EDIT_BYTES=36 };

typedef struct {
    Box tkhd,edts,mdhd;
    uint32_t rate,packets;
} Audio;

static bool get32(Reader *r,Box box,uint64_t pos,uint32_t *value)
{
    unsigned char data[4];
    if (!field(r,box,pos,data,sizeof(data))) return false;
    *value=u32(data);
    return true;
}

static bool audio_table(Reader *r,Box track,Audio *audio,bool original)
{
    Box child={},media={},minf,stbl,stsd,stsz,stts;
    while (next(r,track,&child)) {
        Box *target=nullptr;
        if (is(child,"tkhd")) target=&audio->tkhd;
        else if (is(child,"mdia")) target=&media;
        else if (is(child,"edts")) target=&audio->edts;
        if (target) {
            if (target->end) return false;
            *target=child;
        }
    }
    if (child.end!=track.end || !audio->tkhd.end || !media.end ||
        (audio->edts.end!=0)!=original || !find(r,media,"mdhd",&audio->mdhd) ||
        !find(r,media,"minf",&minf) || !find(r,minf,"stbl",&stbl) ||
        !find(r,stbl,"stsd",&stsd) || !find(r,stbl,"stsz",&stsz) ||
        !find(r,stbl,"stts",&stts)) return false;
    if (!original && audio->tkhd.end>media.start) return false;
    audio->rate=timescale(r,audio->mdhd);
    unsigned char type[4];
    uint32_t count,groups,packets,delta;
    if (audio->rate<8000 || audio->rate>96000 ||
        !get32(r,stsd,4,&count) || count!=1 ||
        !field(r,stsd,12,type,4) || memcmp(type,"mp4a",4) ||
        !get32(r,stsz,8,&audio->packets) || !audio->packets ||
        audio->packets>3600*audio->rate/AAC_SAMPLES+32 ||
        !get32(r,stts,4,&groups) || !get32(r,stts,8,&packets) ||
        !get32(r,stts,12,&delta) || delta!=AAC_SAMPLES) return false;
    if (groups==1) return packets==audio->packets;
    // Some writers already shorten the last packet in the time table.
    return original && groups==2 && packets && packets==audio->packets-1 &&
           get32(r,stts,16,&count) && count==1 && get32(r,stts,20,&delta) &&
           delta && delta<=AAC_SAMPLES;
}

static bool valid(WdMp4Edit edit)
{
    if (edit.rate<8000 || edit.rate>96000 || !edit.packets ||
        edit.packets>3600*edit.rate/AAC_SAMPLES+32 || edit.skip>edit.rate/4 ||
        !edit.duration || edit.duration>3600*edit.rate) return false;
    uint32_t raw=edit.packets*AAC_SAMPLES;
    uint32_t end=edit.skip+edit.duration;
    return raw>=end && raw-end<=AAC_SAMPLES;
}

WdMp4Edit wd_mp4_audio_edit(WdMp4Input source)
{
    Reader r={source,192};
    Tracks t={};
    Audio a={};
    Box edit={};
    if (!tracks(&r,&t) || t.sounds!=1 || !audio_table(&r,t.audio,&a,true) ||
        !next(&r,a.edts,&edit) || !is(edit,"elst") || edit.end!=a.edts.end)
        return (WdMp4Edit){};
    uint32_t version,count,rate;
    if (!get32(&r,edit,0,&version) || (version && version!=0x01000000) ||
        !get32(&r,edit,4,&count) || count!=1) return (WdMp4Edit){};
    unsigned bytes=version ? 8 : 4;
    unsigned char length[8],start[8];
    if (edit.end-edit.body!=12+2*bytes ||
        !field(&r,edit,8,length,bytes) || !field(&r,edit,8+bytes,start,bytes) ||
        !get32(&r,edit,8+2*bytes,&rate) || rate!=65536) return (WdMp4Edit){};
    uint64_t skip=version ? u64(start) : u32(start);
    uint64_t duration=version ? u64(length) : u32(length);
    uint64_t scale=timescale(&r,t.mvhd);
    if (!scale || !duration || duration>3600*scale || skip>a.rate/4 ||
        duration!=track_duration(&r,a.tkhd)) return (WdMp4Edit){};
    uint32_t samples=(uint32_t)((duration*a.rate+scale/2)/scale);
    WdMp4Edit result={a.rate,a.packets,(uint32_t)skip,samples};
    return valid(result) ? result : (WdMp4Edit){};
}

static void put32(unsigned char *dst,uint32_t value)
{
    dst[0]=(unsigned char)(value>>24);
    dst[1]=(unsigned char)(value>>16);
    dst[2]=(unsigned char)(value>>8);
    dst[3]=(unsigned char)value;
}

static bool version_zero(Reader *r,Box box,uint64_t minimum)
{
    unsigned char version;
    return box.end-box.body>=minimum && field(r,box,0,&version,1) && !version;
}

WdMp4Patch wd_mp4_restore_edit(WdMp4Input output,WdMp4Edit edit)
{
    Reader r={output,192};
    Tracks t={};
    Audio a={};
    Box video;
    // Only the simple, final moov written by the Media Foundation file
    // sink. In particular, never move an mdat or write inside the input.
    if (!valid(edit) || !tracks(&r,&t) || !t.media || t.other || t.sounds!=1 ||
        t.moov.end!=output.length || t.moov.body-t.moov.start!=8 ||
        t.moov.end-t.moov.start>MAX_TRAILER || t.audio.body-t.audio.start!=8 ||
        !audio_table(&r,t.audio,&a,false) || edit.rate!=a.rate || edit.packets!=a.packets ||
        !find(&r,t.video,"tkhd",&video) || !version_zero(&r,t.mvhd,100) ||
        !version_zero(&r,a.tkhd,84) || !version_zero(&r,a.mdhd,24))
        return (WdMp4Patch){};
    uint64_t scale=timescale(&r,t.mvhd),picture=track_duration(&r,video);
    uint32_t raw=edit.packets*AAC_SAMPLES,media;
    if (!scale || !picture || picture>=UINT32_MAX || picture>3600*scale ||
        !get32(&r,a.mdhd,16,&media) || (media!=raw && media!=raw-1))
        return (WdMp4Patch){};
    uint64_t span=(scale*edit.duration+edit.rate/2)/edit.rate;
    if (!span || span>=UINT32_MAX) return (WdMp4Patch){};

    uint64_t base=t.moov.start;
    uint32_t size=(uint32_t)(output.length-base);
    unsigned char *data=malloc(size+EDIT_BYTES);
    if (!data || !output.read_at(output.context,base,data,size)) {
        free(data);
        return (WdMp4Patch){};
    }
    put32(data,size+EDIT_BYTES);
    put32(data+(t.audio.start-base),(uint32_t)(t.audio.end-t.audio.start)+EDIT_BYTES);
    put32(data+(t.mvhd.body-base)+16,(uint32_t)(picture>span ? picture : span));
    put32(data+(a.tkhd.body-base)+20,(uint32_t)span);
    put32(data+(a.mdhd.body-base)+16,raw);
    size_t pos=(size_t)(a.tkhd.end-base);
    unsigned char *at=data+pos;
    memmove(at+EDIT_BYTES,at,size-pos);
    put32(at,EDIT_BYTES);
    memcpy(at+4,"edts",4);
    put32(at+8,EDIT_BYTES-8);
    memcpy(at+12,"elst",4);
    put32(at+16,0);
    put32(at+20,1);
    put32(at+24,(uint32_t)span);
    put32(at+28,edit.skip);
    put32(at+32,65536);
    return (WdMp4Patch){base,data,size+EDIT_BYTES};
}
