#include "mkv_time.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"mkv_time:%d %s\n",__LINE__,#x); exit(1); } } while (0)
enum { SECOND=10000000, MOVIE=10210000 };

typedef struct {
    unsigned char data[1024];
    size_t n,start,tag,tracks;
} Buffer;

static void put(Buffer *b,uint64_t value,int n)
{
    CHECK(n>0 && n<=8 && b->n+n<=sizeof(b->data));
    for (int i=n-1;i>=0;i--) b->data[b->n++]=(unsigned char)(value>>(i*8));
}

static size_t open_element(Buffer *b,uint32_t id)
{
    int n=id>0xffffff ? 4 : id>0xffff ? 3 : id>0xff ? 2 : 1;
    put(b,id,n);
    size_t at=b->n;
    put(b,0,2);
    return at;
}

static void close_element(Buffer *b,size_t at)
{
    size_t size=b->n-at-2;
    b->data[at]=(unsigned char)(0x40+(size>>8));
    b->data[at+1]=(unsigned char)size;
}

static void number(Buffer *b,uint32_t id,uint64_t v,int n)
{
    size_t at=open_element(b,id);
    put(b,v,n);
    close_element(b,at);
}

static void string(Buffer *b,uint32_t id,const char *s,bool nul)
{
    size_t at=open_element(b,id);
    do {
        if (*s || nul) put(b,(unsigned char)*s,1);
    } while (*s++);
    close_element(b,at);
}

static void entry(Buffer *b,unsigned type,uint64_t uid)
{
    size_t at=open_element(b,0xae);
    number(b,0x83,type,1);
    number(b,0x73c5,uid,8);
    close_element(b,at);
}

static void tag(Buffer *b,uint64_t uid,const char *value,bool nul)
{
    size_t at=open_element(b,0x7373);
    size_t targets=open_element(b,0x63c0);
    number(b,0x63c5,uid,8);
    close_element(b,targets);
    size_t item=open_element(b,0x67c8);
    string(b,0x45a3,"DURATION",false);
    string(b,0x4487,value,nul);
    close_element(b,item);
    close_element(b,at);
}

static void make(Buffer *b,const char *value,bool nul,int variant)
{
    uint64_t video=UINT64_C(0xe4c33ab15433d781);
    *b=(Buffer){};
    close_element(b,open_element(b,0x1a45dfa3));
    b->start=open_element(b,0x18538067);
    b->tracks=open_element(b,0x1654ae6b);
    if (variant!=3) entry(b,2,variant==4 ? video : 1);
    entry(b,1,video);
    if (variant==1) entry(b,1,3);
    close_element(b,b->tracks);
    b->tag=open_element(b,0x1254c367);
    // Values of audio or unrelated targets are never a duration source.
    tag(b,1,"00:00:00.899000000",false);
    tag(b,variant==2 ? 3 : video,value,nul);
    if (variant==5) tag(b,video,value,nul);
    close_element(b,b->tag);
    size_t cluster=open_element(b,0x1f43b675);
    put(b,0,8);
    close_element(b,cluster);
    close_element(b,b->start);
}

static int64_t get(Buffer *b)
{
    return wd_mkv_video_time(b->data,b->n,b->n,MOVIE);
}

static void delay_track(Buffer *b,const char *codec,uint64_t ns,unsigned variant)
{
    *b=(Buffer){};
    close_element(b,open_element(b,0x1a45dfa3));
    b->start=open_element(b,0x18538067);
    b->tracks=open_element(b,0x1654ae6b);
    entry(b,1,1);
    size_t audio=open_element(b,0xae);
    if (variant==8) number(b,0xbf,0,4);
    number(b,0x83,2,1);
    number(b,0x73c5,2,1);
    string(b,0x86,codec,false);
    if (variant!=4) {
        size_t private=open_element(b,0x63a2);
        put(b,UINT64_C(0x4f70757348656164),8); // OpusHead
        put(b,1,1);
        put(b,variant==5 ? 7 : 2,1);
        put(b,variant==6 ? 0x3701 : 0x3801,2);
        put(b,0,6);
        put(b,variant==7 ? 1 : 0,1);
        close_element(b,private);
    }
    if (variant!=1) number(b,0x56aa,ns,8);
    if (variant==2) number(b,0x56aa,ns,4);
    close_element(b,audio);
    if (variant==3) entry(b,2,3);
    close_element(b,b->tracks);
    close_element(b,open_element(b,0x1f43b675));
    close_element(b,b->start);
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    Buffer b;
    const char *one="00:00:01.000000000";
    for (int variant=0;variant<=5;variant++) {
        make(&b,one,false,variant);
        CHECK(get(&b)==(variant ? MOVIE : SECOND));
    }
    make(&b,one,true,0);
    CHECK(get(&b)==SECOND);
    CHECK(wd_mkv_video_time(b.data,b.n-8,b.n,MOVIE)==SECOND);
    CHECK(wd_mkv_video_time(b.data,b.n,b.n+1,MOVIE)==MOVIE);
    CHECK(wd_mkv_video_time(b.data,b.n,b.n,SECOND-1)==SECOND-1);
    CHECK(wd_mkv_video_time(b.data,b.n,b.n,2*SECOND)==2*SECOND);
    CHECK(wd_mkv_video_time(b.data,WD_MKV_PREFIX+1,WD_MKV_PREFIX+1,MOVIE)==MOVIE);
    CHECK(wd_mkv_video_time(nullptr,b.n,b.n,MOVIE)==MOVIE);
    for (size_t i=0;i<b.n-8;i++) {
        CHECK(wd_mkv_video_time(b.data,i,b.n,MOVIE)==MOVIE);
        CHECK(wd_mkv_video_time(b.data,i,i,MOVIE)==MOVIE);
    }
    unsigned char saved=b.data[b.start];
    b.data[b.start]=0xff;
    CHECK(get(&b)==MOVIE);
    b.data[b.start]=saved;
    for (size_t i=0;i<b.n;i++) {
        for (int j=0;j<8;j++) {
            b.data[i]^=(unsigned char)(1<<j);
            int64_t time=get(&b);
            CHECK(time<=MOVIE && time>=MOVIE-SECOND/3);
            b.data[i]^=(unsigned char)(1<<j);
        }
    }
    const char *bad[]={"","00:00:01.00000000","00:00:01.0000000000","00:00:00.000000000",
        "00:00:61.000000000","00.00:01.000000000","00:00:01.00X000000","00:00:01.040000000"};
    for (size_t i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        make(&b,bad[i],false,0);
        CHECK(get(&b)==MOVIE);
    }
    make(&b,"00:00:01.001000051",false,0);
    CHECK(get(&b)==SECOND+10001);
    for (unsigned i=0;i<9;i++) {
        delay_track(&b,"A_OPUS",6500000,i);
        WdMkvAudio audio=wd_mkv_audio(b.data,b.n,b.n);
        CHECK(audio.delay==(i ? 0 : 65000));
        if (!i) {
            CHECK(audio.skip_at && audio.skip_at+1<b.n);
            CHECK(b.data[audio.skip_at]==0x38 && b.data[audio.skip_at+1]==1);
        } else CHECK(!audio.skip_at);
        for (size_t j=0;j<b.n;j++) CHECK(!wd_mkv_audio(b.data,j,b.n).delay);
    }
    delay_track(&b,"A_VORBIS",2666667,0);
    CHECK(wd_mkv_audio(b.data,b.n,b.n).delay==26667);
    CHECK(!wd_mkv_audio(b.data,b.n,b.n).skip_at);
    CHECK(get(&b)==MOVIE);
    delay_track(&b,"A_OPUS",UINT64_MAX,0);
    CHECK(!wd_mkv_audio(b.data,b.n,b.n).delay);
    delay_track(&b,"A_AAC",6500000,0);
    CHECK(!wd_mkv_audio(b.data,b.n,b.n).delay);
    puts("Matroska track selection, padding, precision, truncation and bounded metadata OK");
    return 0;
}
