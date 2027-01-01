#include "mkv_time.h"
#include <string.h>

// RFC 8794 VINT and RFC 9559 TrackUID. Only descend through the fixed
// Tracks and Tags paths preceding the first Cluster. Never decode a block,
// follow SeekHead offsets, walk nested tags or allocate a declared size.
typedef struct {
    const unsigned char *p;
    size_t n;
} Span;

static bool integer(Span *s,bool id,uint64_t *value)
{
    if (!s->n || !s->p[0]) return false;
    unsigned marker=0x80,width=1;
    while (!(s->p[0]&marker)) { marker>>=1; ++width; }
    if (width>s->n || (id && width>4)) return false;
    uint64_t v=s->p[0]&(marker-1);
    for (unsigned i=1;i<width;i++) v=(v<<8)+s->p[i];
    uint64_t flag=UINT64_C(1)<<(7*width);
    if (v==flag-1) return false; // unknown size, or an invalid ID
    *value=id ? v|flag : v;
    s->p+=width;
    s->n-=width;
    return true;
}

static bool header(Span *s,uint32_t *id,uint64_t *size)
{
    uint64_t key;
    if (!integer(s,true,&key) || !integer(s,false,size)) return false;
    *id=(uint32_t)key;
    return true;
}

static bool next(Span *s,uint32_t *id,Span *body)
{
    uint64_t size;
    if (!header(s,id,&size) || size>s->n) return false;
    *body=(Span){s->p,(size_t)size};
    s->p+=size;
    s->n-=size;
    return true;
}

static bool field(Span s,uint32_t key,Span *out)
{
    *out=(Span){};
    while (s.n) {
        uint32_t id;
        Span body;
        if (!next(&s,&id,&body)) return false;
        if (id!=key) continue;
        if (out->p) return false;
        *out=body;
    }
    return out->p!=nullptr;
}

static bool number(Span s,uint32_t key,uint64_t *value)
{
    Span b;
    if (!field(s,key,&b) || !b.n || b.n>8) return false;
    uint64_t v=0;
    for (size_t i=0;i<b.n;i++) v=(v<<8)+b.p[i];
    *value=v;
    return v!=0;
}

static bool single_video(Span tracks,uint64_t *video,Span *sound)
{
    bool audio=false;
    uint64_t ids[32];
    unsigned count=0;
    *video=0;
    while (tracks.n) {
        Span entry;
        uint32_t id;
        if (!next(&tracks,&id,&entry)) return false;
        if (id!=0xae) continue;
        uint64_t type,uid;
        if (count>=32 || !number(entry,0x83,&type) || !number(entry,0x73c5,&uid)) return false;
        for (unsigned i=0;i<count;i++) if (ids[i]==uid) return false;
        ids[count++]=uid;
        if (type==2) {
            if (sound && audio) return false;
            if (sound) *sound=entry;
            audio=true;
        }
        if (type!=1) continue;
        if (*video) return false;
        *video=uid;
    }
    return *video && audio;
}

static int64_t duration(Span value)
{
    // Common FFmpeg and MKVToolNix format HH:MM:SS.nnnnnnnnn.
    if (value.n==19 && value.p[18]==0) --value.n;
    if (value.n!=18 || value.p[2]!=':' || value.p[5]!=':' || value.p[8]!='.') return 0;
    unsigned digits[4]={};
    for (unsigned i=0;i<18;i++) {
        if (i==2 || i==5 || i==8) continue;
        if (value.p[i]<'0' || value.p[i]>'9') return 0;
        unsigned index=i<9 ? i/3 : 3;
        digits[index]=digits[index]*10+(value.p[i]-'0');
    }
    if (digits[0]>1 || digits[1]>=60 || digits[2]>=60) return 0;
    int64_t seconds=digits[0]*3600+digits[1]*60+digits[2];
    return seconds*10000000+(digits[3]+50)/100;
}

static int64_t track_time(Span tags,uint64_t track)
{
    int64_t time=0;
    while (tags.n) {
        Span tag,targets;
        uint32_t id;
        if (!next(&tags,&id,&tag)) return 0;
        if (id!=0x7373) continue;
        uint64_t uid;
        if (!field(tag,0x63c0,&targets) || !number(targets,0x63c5,&uid) || uid!=track) continue;
        while (tag.n) {
            Span item,name,value;
            if (!next(&tag,&id,&item)) return 0;
            if (id!=0x67c8 || !field(item,0x45a3,&name) || name.n!=8 || memcmp(name.p,"DURATION",8))
                continue;
            if (time || !field(item,0x4487,&value)) return 0;
            time=duration(value);
            if (!time) return 0;
        }
    }
    return time;
}

static bool sections(const unsigned char *data,size_t bytes,uint64_t file_size,Span *tracks,Span *tags,
                     bool *checksum)
{
    if (!data || bytes>WD_MKV_PREFIX || bytes>file_size) return false;
    Span s={data,bytes},body;
    uint32_t id;
    uint64_t length;
    if (!next(&s,&id,&body) || id!=0x1a45dfa3 || !header(&s,&id,&length) ||
        id!=0x18538067 || length!=file_size-(bytes-s.n)) return false;
    for (;;) {
        if (!header(&s,&id,&length)) return false;
        if (id==0xbf && checksum) *checksum=true;
        if (id==0x1f43b675) return tracks->p && length<=file_size-(bytes-s.n);
        if (length>s.n) return false;
        if (id==0x1654ae6b || id==0x1254c367) {
            Span *element=id==0x1654ae6b ? tracks : tags;
            if (element->p) return false;
            *element=(Span){s.p,(size_t)length};
        }
        s.p+=length;
        s.n-=length;
    }
}

int64_t wd_mkv_video_time(const unsigned char *data,size_t bytes,uint64_t file_size,int64_t movie)
{
    enum { SECOND=10000000 };
    Span tracks={},tags={};
    if (movie<=0 || movie>3600LL*SECOND || !sections(data,bytes,file_size,&tracks,&tags,nullptr)) return movie;
    uint64_t uid;
    if (!single_video(tracks,&uid,nullptr)) return movie;
    int64_t ticks=track_time(tags,uid);
    return ticks>=SECOND/60 && ticks<movie && movie-ticks<=SECOND/3 ? ticks : movie;
}

WdMkvAudio wd_mkv_audio(const unsigned char *data,size_t bytes,uint64_t file_size)
{
    Span tracks={},tags={},audio={},codec,header;
    uint64_t uid,ns;
    bool checksum=false;
    if (!sections(data,bytes,file_size,&tracks,&tags,&checksum) || !single_video(tracks,&uid,&audio) ||
        !number(audio,0x56aa,&ns) || ns>80000000 || !field(audio,0x86,&codec))
        return (WdMkvAudio){};
    WdMkvAudio out={.delay=(int64_t)((ns+50)/100)};
    // The tags of coextensive tracks can differ by CodecDelay and the
    // rounding of start/end timestamps. Limit only that short audio tail.
    int64_t video=track_time(tags,uid);
    if (video>0 && number(audio,0x73c5,&uid)) {
        int64_t sound=track_time(tags,uid);
        if (sound>=video && sound-video<=out.delay+20000) out.end=video;
    }
    if (codec.n==8 && !memcmp(codec.p,"A_VORBIS",8)) return out;
    // CRC-32 is the first child of the protected master element (RFC 8794).
    // Leave the native reader's view intact if a checksum covers OpusHead.
    if (checksum || tracks.p[0]==0xbf || audio.p[0]==0xbf) return (WdMkvAudio){};
    // Let our clock perform the pre-skip once. Require matching OpusHead
    // and CodecDelay, mono/stereo mapping family 0 and a known version.
    if (codec.n!=6 || memcmp(codec.p,"A_OPUS",6) || !field(audio,0x63a2,&header) ||
        header.n!=19 || memcmp(header.p,"OpusHead",8) || header.p[8]!=1 ||
        (header.p[9]!=1 && header.p[9]!=2) || header.p[18]) return (WdMkvAudio){};
    unsigned skip=header.p[10]+256u*header.p[11];
    if (!skip || skip!=(ns*48000+500000000)/1000000000) return (WdMkvAudio){};
    out.skip_at=(size_t)(header.p-data)+10;
    return out;
}
