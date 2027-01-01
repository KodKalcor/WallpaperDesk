#include "mp4_time.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"mp4_time:%d %s\n",__LINE__,#x); exit(1); } } while (0)
enum { SECOND=10000000 };
typedef struct {
    unsigned char data[4096];
    size_t size,limit,video,movie,moov,mdat;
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

static bool read_at(void *context,uint64_t at,void *dst,size_t bytes)
{
    Fixture *f=context;
    CHECK(at<=f->limit && bytes<=f->limit-at && bytes<=8);
    CHECK(++f->reads<=192);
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
    return 0;
}
