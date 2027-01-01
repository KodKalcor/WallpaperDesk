// Run the actual frame loop against deterministic AVFoundation stand-ins.
// A device test remains necessary for codec availability and file output.
#include "native.h"
#include "export.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <time.h>
#include <string.h>
#define CHECK(e) do { if (!(e)) { fprintf(stderr,"AV export %d: %s\n",__LINE__,#e); exit(1); } } while (0)

typedef struct {
    int w,h,pitch;
    uint8_t bytes[192];
    unsigned locks;
} Picture;
static Picture fixture_source,destination;
static int video_reader,audio_reader,video_writer,audio_writer,reader,writer,adaptor,other,fixture_sound,fixture_frame;
static unsigned taken[2],appended[2],finished[2],released,aborted,submitted;
static int fail;
static WdExport *current;
static unsigned blocked_steps;
static unsigned seeks;

static Obj named(const char *s) { (void)s; return &other; }
static Obj get(Obj obj,const char *s)
{
    CHECK(obj);
    if (!strcmp(s,"firstObject")) return obj;
    if (!strcmp(s,"copyNextSampleBuffer")) {
        bool a=obj==&audio_reader;
        CHECK(a || obj==&video_reader);
        if (taken[a]>=(a ? 5u : 3u)) return nullptr;
        taken[a]++;
        return a ? &fixture_sound : &fixture_frame;
    }
    return &other;
}
static void action(Obj obj,const char *s)
{
    if (!strcmp(s,"markAsFinished")) finished[obj==&audio_writer]++;
    if (!strcmp(s,"cancelReading") || !strcmp(s,"cancelWriting")) aborted++;
}
static bool yes(Obj obj,const char *s)
{
    CHECK(obj);
    if (fail==7 && !strcmp(s,"isReadyForMoreMediaData")) return false;
    return strcmp(s,"hasProtectedContent")!=0;
}
static long fixture_status(Obj obj,const char *s)
{
    CHECK(obj && !strcmp(s,"status"));
    return 1;
}
static Obj simple(Obj obj,const char *s,...)
{
    (void)obj;
    if (!strcmp(s,"tracksWithMediaType:")) {
        va_list args;
        va_start(args,s);
        Obj type=va_arg(args,Obj);
        va_end(args);
        return type==&audio_reader ? &audio_reader : &video_reader;
    }
    return &other;
}
static bool accept(Obj obj,const char *s,Obj item)
{
    if (!strcmp(s,"appendSampleBuffer:")) {
        CHECK(obj==&audio_writer && item==&fixture_sound);
        appended[1]++;
        if (fail==5) return false;
    }
    return true;
}
static void fixture_end(Obj obj,const char *s,MediaTime time)
{
    CHECK(obj==&writer);
    if (!strcmp(s,"endSessionAtSourceTime:")) CHECK(time.value==120 && time.scale==1000);
}
static void fixture_range(Obj obj,const char *s,WdTimeRange range)
{
    CHECK(obj==&reader && !strcmp(s,"setTimeRange:"));
    CHECK(current && current->comparison && !taken[0] && !taken[1]);
    CHECK(range.start.scale==1000 && range.duration.scale==1000);
    CHECK(range.start.value==18+42*(int)current->sample && range.duration.value+range.start.value==120);
    CHECK(range.start.flags==1 && range.duration.flags==1 && !range.start.epoch && !range.duration.epoch);
    ++seeks;
}
static Obj create(Obj obj,const char *s,Obj item,...)
{
    (void)obj;
    if (!strcmp(s,"assetReaderWithAsset:error:")) return &reader;
    if (!strcmp(s,"assetReaderTrackOutputWithTrack:outputSettings:"))
        return item==&audio_reader ? &audio_reader : &video_reader;
    if (!strcmp(s,"assetWriterInputPixelBufferAdaptorWithAssetWriterInput:sourcePixelBufferAttributes:"))
        return &adaptor;
    return &other;
}
static Obj make(Obj obj,const char *s,Obj item,...)
{
    (void)obj;
    if (!strcmp(s,"assetWriterWithURL:fileType:error:")) return &writer;
    if (!strcmp(s,"assetWriterInputWithMediaType:outputSettings:sourceFormatHint:"))
        return item==&audio_reader ? &audio_writer : &video_writer;
    return &other;
}
static bool submit(Obj obj,const char *s,Obj image,MediaTime t)
{
    CHECK(obj==&adaptor && !strcmp(s,"appendPixelBuffer:withPresentationTime:"));
    CHECK(image==&destination && !fixture_source.locks && !destination.locks);
    CHECK(t.value==appended[0]*40 && t.scale==1000);
    for (int y=0;y<destination.h*3/2;y++) {
        const uint8_t *row=destination.bytes+y*destination.pitch;
        CHECK(row[4]==0xde && row[7]==0xde);
        if (y<destination.h) CHECK(row[0]>210 && row[3]<36);
        else CHECK(row[0]==90 && row[1]==240 && row[2]==90 && row[3]==240);
    }
    if (fail==1) return false;
    if (fail==2) atomic_store(&current->cancel,true);
    appended[0]++;
    return true;
}
static void drop(Obj o)
{
    CHECK(o==&destination || o==&fixture_frame || o==&fixture_sound);
    released++;
}
Apple oc={.class_named=named,.release_cf=drop};
WdTransform wd_transform_of(Obj obj,const char *key)
{
    CHECK(obj && !strcmp(key,"preferredTransform"));
    return *(WdTransform *)obj;
}
Obj wd_constant(const char *s) { return !strcmp(s,"AVMediaTypeAudio") ? &audio_reader : &other; }
Obj wd_file_url(const char *s) { return named(s); }
Obj wd_media_asset(const char *s) { return named(s); }
void wd_drop(Obj obj) { (void)obj; }
MediaTime wd_duration(Obj obj) { (void)obj; return (MediaTime){120,1000,1,0}; }

#undef A0
#undef A1
#undef A2
#undef A3
#define A0(T,obj,s) _Generic((T *)0,Obj *:get,void *:action,bool *:yes,long *:fixture_status)((obj),(s))
#define A1(T,obj,s,a,x) ((T)_Generic((T *)0,bool *:accept,default: \
        _Generic((a *)0,MediaTime *:fixture_end,WdTimeRange *:fixture_range,default:simple))((obj),(s),(x)))
#define A2(T,obj,s,a,x,b,y) ((T)_Generic((T *)0,bool *:submit,default:create)((obj),(s),(x),(y)))
#define A3(T,obj,s,a,x,b,y,c,z) ((T)make((obj),(s),(x),(y),(z)))
#define nanosleep(...) ((void)++blocked_steps)
#include "../../platforms/apple/avexport.c"
#undef nanosleep

static size_t width(Obj obj,size_t i) { return ((Picture *)obj)->w>>i; }
static size_t height(Obj obj,size_t i) { return ((Picture *)obj)->h>>i; }
static size_t stride(Obj obj,size_t i) { (void)i; return ((Picture *)obj)->pitch; }
static size_t planes(Obj obj) { (void)obj; return 2; }
static uint32_t format(Obj obj) { (void)obj; return NV12; }
static void *plane(Obj obj,size_t i)
{
    Picture *p=obj;
    CHECK(p->locks==1);
    return p->bytes+(i ? p->h*p->pitch : 0);
}
static Obj image(Obj obj) { CHECK(obj==&fixture_frame); return &fixture_source; }
static MediaTime stamp(Obj obj)
{
    CHECK(obj==&fixture_frame);
    return (MediaTime){fail==3 ? 0 : (taken[0]-1)*40,1000,1,0};
}
static int allocate(Obj mem,Obj pool,Obj *out)
{
    CHECK(!mem && pool && !destination.locks);
    if (fail==4) return -1;
    *out=&destination;
    return 0;
}
static int lock(Obj obj,unsigned long flags)
{
    Picture *p=obj;
    CHECK(!p->locks && flags==(obj==&fixture_source));
    p->locks++;
    return 0;
}
static int unlock(Obj obj,unsigned long flags)
{
    Picture *p=obj;
    CHECK(p->locks==1 && flags==(obj==&fixture_source));
    p->locks--;
    return 0;
}
static bool finish(Obj obj) { CHECK(obj==&writer); submitted++; return fail!=6; }

static void test(int mode,bool audio)
{
    fail=mode;
    taken[0]=taken[1]=appended[0]=appended[1]=finished[0]=finished[1]=released=aborted=submitted=0;
    fixture_source=(Picture){.w=4,.h=2,.pitch=8};
    destination=(Picture){.w=4,.h=8,.pitch=8};
    memset(destination.bytes,0xde,sizeof(destination.bytes));
    memset(fixture_source.bytes,16,4);
    memset(fixture_source.bytes+8,235,4);
    memcpy(fixture_source.bytes+16,(uint8_t[]){90,240,90,240},4);
    WdExport job={.width=4,.height=8,.detail=WD_DETAIL_BALANCED};
    current=&job;
    WdMovie movie={.w=2,.h=4,.ms=120,.turn=90,.video=true,.audio=audio,.aac=audio};
    bool ok=wd_av_encode(&job,&movie,"/source.mp4","/new.mp4");
    current=nullptr;
    if (mode==7) CHECK(blocked_steps==6000 && !taken[0] && !taken[1]);
    CHECK(ok==(mode==0) && !fixture_source.locks && !destination.locks);
    if (ok) {
        CHECK(appended[0]==3 && appended[1]==(audio ? 5u : 0u));
        CHECK(finished[0]==1 && finished[1]==(unsigned)audio && !aborted && submitted==1);
        CHECK(released==(audio ? 11u : 6u) && atomic_load(&job.permille)==666);
        WdComparison *pair=malloc(sizeof(*pair));
        CHECK(pair);
        current=&job;
        job.comparison=pair;
        seeks=0;
        for (unsigned i=0;i<3;i++) {
            taken[0]=taken[1]=released=aborted=0;
            job.sample=i;
            CHECK(wd_av_encode(&job,&movie,"/source.mp4",nullptr));
            CHECK(taken[0]==1 && !taken[1] && released==1 && aborted==1 && seeks==i+1);
            CHECK(pair->width==4 && pair->height==8 && !fixture_source.locks);
            for (int j=0;j<2;j++) {
                CHECK((pair->pixels[j][0]>>24)==255 && (pair->pixels[j][3]>>24)==255);
                CHECK(((pair->pixels[j][0]>>8)&255)>((pair->pixels[j][3]>>8)&255)+140);
            }
        }
        CHECK(!wd_av_encode(&job,&movie,"/source.mp4","/new.mp4"));
        atomic_store(&job.cancel,true);
        CHECK(!wd_av_encode(&job,&movie,"/source.mp4",nullptr) && seeks==3);
        CHECK(appended[0]==3 && appended[1]==(audio ? 5u : 0u) && submitted==1);
        free(pair);
        current=nullptr;
    } else CHECK(aborted==2);
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    CHECK(rotation(&(WdTransform){1,0,0,1,0,0})==0);
    CHECK(rotation(&(WdTransform){0,1,-1,0,1080,0})==90);
    CHECK(rotation(&(WdTransform){-1,0,0,-1,1920,1080})==180);
    CHECK(rotation(&(WdTransform){0,-1,1,0,0,1920})==270);
    CHECK(rotation(&(WdTransform){-1,0,0,1,1920,0})<0);
    api=(Functions){.image=image,.stamp=stamp,.lock=lock,.unlock=unlock,.planes=planes,
        .width=width,.height=height,.stride=stride,.format=format,.base=plane,.allocate=allocate,
        .finish=finish,.available=true};
    test(0,false);
    for (int i=0;i<=7;i++) test(i,true);
    puts("Apple export simulation: rotated NV12, three previews, padded writes, AAC, timestamps, failures and cancellation OK");
    return 0;
}
