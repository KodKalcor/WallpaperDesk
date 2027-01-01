#include "mp4_time.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"mp4_time:%d %s\n",__LINE__,#x); exit(1); } } while (0)
enum { SECOND=10000000 };
typedef struct {
    unsigned char data[4096];
    size_t size,limit,video,movie,moov,mdat;
    size_t audio,edit,media,sizes,timing;
    unsigned reads,fail;
} Fixture;

static void put(unsigned char *p,uint64_t value,int bytes)
{
    while (bytes) {
        p[--bytes]=(unsigned char)value;
        value>>=8;
    }
}

static size_t box(Fixture *f,const char *name,int payload)
{
    size_t start=f->size;
    f->size+=8+payload;
    CHECK(f->size<=sizeof(f->data));
    put(f->data+start,8+payload,4);
    memcpy(f->data+start+4,name,4);
    return start;
}

static void close_box(Fixture *f,size_t start)
{
    put(f->data+start,f->size-start,4);
}

static size_t track(Fixture *f,const char *kind,bool wide,uint64_t duration)
{
    size_t start=box(f,"trak",0);
    size_t tkhd=box(f,"tkhd",wide ? 96 : 84)+8;
    f->data[tkhd]=wide;
    put(f->data+tkhd+(wide ? 28 : 20),duration,wide ? 8 : 4);
    size_t media=box(f,"mdia",0);
    size_t handler=box(f,"hdlr",24)+8;
    memcpy(f->data+handler+8,kind,4);
    close_box(f,media);
    close_box(f,start);
    return tkhd;
}

static void make(Fixture *f,bool wide,uint32_t scale,uint64_t duration)
{
    *f=(Fixture){};
    box(f,"ftyp",16);
    f->mdat=box(f,"mdat",40);
    put(f->data+f->mdat,1,4);
    put(f->data+f->mdat+8,48,8);
    f->moov=box(f,"moov",0);
    f->movie=box(f,"mvhd",wide ? 112 : 100)+8;
    f->data[f->movie]=wide;
    put(f->data+f->movie+(wide ? 20 : 12),scale,4);
    track(f,"soun",false,49151);
    f->video=track(f,"vide",wide,duration);
    close_box(f,f->moov);
}

static void movie_with_audio(Fixture *f,bool source,bool wide,uint32_t scale)
{
    *f=(Fixture){};
    box(f,"ftyp",16);
    f->mdat=box(f,"mdat",40);
    memset(f->data+f->mdat+8,0x55,40);
    f->moov=box(f,"moov",0);
    f->movie=box(f,"mvhd",100)+8;
    put(f->data+f->movie+12,scale,4);
    put(f->data+f->movie+16,scale+1,4);
    f->video=track(f,"vide",false,scale);
    size_t start=box(f,"trak",0);
    f->audio=box(f,"tkhd",84)+8;
    put(f->data+f->audio+20,source ? scale : 49151,4);
    if (source) {
        size_t edits=box(f,"edts",0);
        f->edit=box(f,"elst",wide ? 28 : 20)+8;
        unsigned char *p=f->data+f->edit;
        unsigned bytes=wide ? 8 : 4;
        p[0]=wide;
        put(p+4,1,4);
        put(p+8,scale,bytes);
        put(p+8+bytes,1024,bytes);
        put(p+8+2*bytes,65536,4);
        close_box(f,edits);
    }
    size_t mdia=box(f,"mdia",0);
    f->media=box(f,"mdhd",24)+8;
    put(f->data+f->media+12,48000,4);
    put(f->data+f->media+16,source ? 49152 : 49151,4);
    size_t handler=box(f,"hdlr",24)+8;
    memcpy(f->data+handler+8,"soun",4);
    size_t minf=box(f,"minf",0);
    size_t table=box(f,"stbl",0);
    size_t stsd=box(f,"stsd",16)+8;
    put(f->data+stsd+4,1,4);
    put(f->data+stsd+8,8,4);
    memcpy(f->data+stsd+12,"mp4a",4);
    f->sizes=box(f,"stsz",12)+8;
    put(f->data+f->sizes+4,8,4);
    put(f->data+f->sizes+8,48,4);
    f->timing=box(f,"stts",24)+8;
    put(f->data+f->timing+4,1,4);
    put(f->data+f->timing+8,48,4);
    put(f->data+f->timing+12,1024,4);
    close_box(f,table);
    close_box(f,minf);
    close_box(f,mdia);
    close_box(f,start);
    close_box(f,f->moov);
}

static bool read_at(void *context,uint64_t at,void *dst,size_t bytes)
{
    Fixture *f=context;
    CHECK(at<=f->limit && bytes<=f->limit-at);
    bool trailer=at==f->moov && bytes==f->size-f->moov;
    CHECK(bytes<=8 || trailer);
    CHECK(++f->reads<=192+(unsigned)trailer);
    if (f->reads==f->fail) return false;
    memcpy(dst,f->data+at,bytes);
    return true;
}

static int64_t visual(Fixture *f,size_t length,int64_t movie)
{
    CHECK(length<=sizeof(f->data));
    f->limit=length;
    f->reads=0;
    return wd_mp4_video_time((WdMp4Input){f,length,read_at},movie);
}

static WdMp4Input file(Fixture *f,size_t length)
{
    CHECK(length<=sizeof(f->data));
    f->limit=length;
    f->reads=0;
    return (WdMp4Input){f,length,read_at};
}

static WdMp4Edit original(Fixture *f)
{
    return wd_mp4_audio_edit(file(f,f->size));
}

static WdMp4Patch restore(Fixture *f,WdMp4Edit edit)
{
    return wd_mp4_restore_edit(file(f,f->size),edit);
}

static void test_edit(bool wide,uint32_t scale)
{
    Fixture s,m;
    movie_with_audio(&s,true,wide,scale);
    WdMp4Edit edit=original(&s);
    CHECK(edit.rate==48000 && edit.packets==48 && edit.skip==1024 && edit.duration==48000);
    unsigned count=s.reads;
    for (unsigned i=1;i<=count;i++) {
        s.fail=i;
        CHECK(!original(&s).packets);
    }
    s.fail=0;
    for (size_t i=0;i<s.size;i++) CHECK(!wd_mp4_audio_edit(file(&s,i)).packets);
    CHECK(!restore(&s,edit).data); // No duplicate edit.
    movie_with_audio(&m,false,false,48000);
    CHECK(!original(&m).packets);
    WdMp4Patch patch=restore(&m,edit);
    CHECK(patch.data && patch.offset==m.moov && patch.offset+patch.size==m.size+36);
    count=m.reads;
    for (unsigned i=1;i<=count;i++) {
        m.fail=i;
        CHECK(!restore(&m,edit).data);
    }
    m.fail=0;
    for (size_t i=0;i<m.size;i++) CHECK(!wd_mp4_restore_edit(file(&m,i),edit).data);
    CHECK(!restore(&m,(WdMp4Edit){}).data);
    CHECK(!restore(&m,(WdMp4Edit){44100,48,1024,48000}).data);
    CHECK(!restore(&m,(WdMp4Edit){48000,49,1024,49024}).data);
    CHECK(!restore(&m,(WdMp4Edit){48000,48,UINT32_MAX,48000}).data);
    CHECK(!restore(&m,(WdMp4Edit){48000,48,1024,UINT32_MAX}).data);
    CHECK(!restore(&m,(WdMp4Edit){48000,UINT32_MAX,1024,48000}).data);
    Fixture after=m;
    CHECK(patch.size<=sizeof(after.data)-patch.offset);
    memcpy(after.data+patch.offset,patch.data,patch.size);
    after.size=patch.offset+patch.size;
    free(patch.data);
    WdMp4Edit again=original(&after);
    CHECK(again.packets==48 && again.skip==1024 && again.rate==48000 && again.duration==48000);
    CHECK(!memcmp(m.data,after.data,m.moov));
    unsigned char b[4];
    put(b,48000,4);
    CHECK(!memcmp(b,after.data+m.movie+16,4) && !memcmp(b,after.data+m.audio+20,4));
    put(b,49152,4);
    CHECK(!memcmp(b,after.data+m.media+36+16,4));
    CHECK(!restore(&after,edit).data);
    CHECK(visual(&after,after.size,SECOND+1)==SECOND);

    // Non-unit rates, negative media times, compound edits, unsupported
    // sample tables and an unaccounted-for tail must be left alone.
    unsigned bytes=wide ? 8 : 4;
    unsigned char *elst=s.data+s.edit;
    put(elst+8+2*bytes,32768,4);
    CHECK(!original(&s).packets);
    put(elst+8+2*bytes,65536,4);
    put(elst+8+bytes,UINT64_MAX,bytes);
    CHECK(!original(&s).packets);
    put(elst+8+bytes,1024,bytes);
    put(elst+4,2,4);
    CHECK(!original(&s).packets);
    put(elst+4,1,4);
    put(elst+8,scale-1,bytes);
    CHECK(!original(&s).packets);
    put(elst+8,scale,bytes);
    put(s.data+s.timing+4,2,4);
    put(s.data+s.timing+8,47,4);
    put(s.data+s.timing+16,1,4);
    put(s.data+s.timing+20,896,4);
    CHECK(original(&s).packets==48);
    put(s.data+s.timing+20,1025,4);
    CHECK(!original(&s).packets);
    put(s.data+s.timing+20,896,4);
    put(s.data+s.sizes+8,0,4);
    CHECK(!original(&s).packets);
    put(m.data+m.timing+12,960,4);
    CHECK(!restore(&m,edit).data);
    put(m.data+m.timing+12,1024,4);
    put(m.data+m.media+16,49150,4);
    CHECK(!restore(&m,edit).data);
    put(m.data+m.media+16,49151,4);
    m.data[m.audio]=1;
    CHECK(!restore(&m,edit).data);
    m.data[m.audio]=0;
    box(&m,"free",4);
    CHECK(!restore(&m,edit).data);
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    Fixture f;
    const int64_t tail=SECOND+239790;
    for (int wide=0;wide<=1;++wide) {
        make(&f,wide,48000,48000);
        CHECK(visual(&f,f.size,tail)==SECOND);
        CHECK(visual(&f,f.size,SECOND)==SECOND);
        CHECK(visual(&f,f.size,SECOND-1)==SECOND-1);
        CHECK(visual(&f,f.size,2*SECOND)==2*SECOND);
        for (size_t i=0;i<f.size;i++) CHECK(visual(&f,i,tail)==tail);
        CHECK(visual(&f,f.size,tail)==SECOND);
        unsigned count=f.reads;
        for (unsigned i=1;i<=count;i++) {
            f.fail=i;
            CHECK(visual(&f,f.size,tail)==tail);
        }
        f.fail=0;
        f.data[f.video]=2;
        CHECK(visual(&f,f.size,tail)==tail);
        f.data[f.video]=wide;
        f.data[f.movie]=2;
        CHECK(visual(&f,f.size,tail)==tail);
        make(&f,wide,0,48000);
        CHECK(visual(&f,f.size,tail)==tail);
        make(&f,wide,48000,0);
        CHECK(visual(&f,f.size,tail)==tail);
        make(&f,wide,48000,UINT64_MAX);
        CHECK(visual(&f,f.size,tail)==tail);
    }
    make(&f,true,UINT32_MAX,(uint64_t)UINT32_MAX*3500);
    CHECK(visual(&f,f.size,3500LL*SECOND+1)==3500LL*SECOND);
    make(&f,false,30000,31031);
    CHECK(visual(&f,f.size,10600000)==10343667);
    make(&f,false,48000,48000);
    put(f.data+f.moov,0,4);
    CHECK(visual(&f,f.size,tail)==SECOND);
    put(f.data+f.mdat+8,UINT64_MAX,8);
    CHECK(visual(&f,f.size,tail)==tail);
    make(&f,false,48000,48000);
    track(&f,"vide",false,48000);
    close_box(&f,f.moov);
    CHECK(visual(&f,f.size,tail)==tail);
    make(&f,false,48000,48000);
    box(&f,"mvex",0);
    close_box(&f,f.moov);
    CHECK(visual(&f,f.size,tail)==tail);
    make(&f,false,48000,48000);
    box(&f,"moov",0);
    CHECK(visual(&f,f.size,tail)==tail);
    make(&f,false,48000,48000);
    box(&f,"moof",0);
    CHECK(visual(&f,f.size,tail)==tail);
    make(&f,false,48000,48000);
    for (int i=0;i<250;i++) box(&f,"free",0);
    close_box(&f,f.moov);
    CHECK(visual(&f,f.size,tail)==tail);
    puts("MP4 video clock, bounded reads, version 0/1 and duration fallback OK");
    test_edit(false,48000);
    test_edit(true,1000);
    puts("AAC edit, original packet timing and safe fallback OK");
    return 0;
}
