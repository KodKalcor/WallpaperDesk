#include "native.h"
#include "export.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __APPLE__
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <pthread.h>
#endif

// Core Media and Core Video use the same opaque C references on both
// supported Apple architectures. Resolve them only for an offline export.
typedef struct {
    uint32_t (*subtype)(Obj);
    Extent (*dimensions)(Obj,unsigned char,unsigned char);
    Obj (*image)(Obj);
    MediaTime (*stamp)(Obj);
    int (*lock)(Obj,unsigned long),(*unlock)(Obj,unsigned long);
    size_t (*planes)(Obj),(*width)(Obj,size_t),(*height)(Obj,size_t),(*stride)(Obj,size_t);
    uint32_t (*format)(Obj);
    void *(*base)(Obj,size_t);
    Obj (*copy_attachment)(Obj,Obj,uint32_t *);
    int (*allocate)(Obj,Obj,Obj *);
    bool (*finish)(Obj);
    bool available;
} Functions;
static Functions api;
enum { NV12=0x34323076, AVC=0x61766331, AAC=0x61616320, READING=1, WRITING=1, COMPLETE=2 };

#ifdef __APPLE__
static bool finish(Obj writer)
{
    dispatch_semaphore_t signal=dispatch_semaphore_create(0);
    if (!signal) return false;
    // The encoder and this wait run on a worker. The completion block
    // captures only the semaphore, never UI or sample-buffer storage.
    typedef void (^Completed)(void);
    Completed done=^{ dispatch_semaphore_signal(signal); };
    A1(void,writer,"finishWritingWithCompletionHandler:",Completed,done);
    dispatch_semaphore_wait(signal,DISPATCH_TIME_FOREVER);
    dispatch_release(signal);
    return A0(long,writer,"status")==COMPLETE;
}

static void load(void)
{
    if (!dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo",RTLD_NOW|RTLD_GLOBAL) ||
        !dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia",RTLD_NOW|RTLD_GLOBAL)) return;
#define LOAD(field,name) do { void *p=dlsym(RTLD_DEFAULT,#name); if (!p) return; \
                              memcpy(&api.field,&p,sizeof(p)); } while (0)
    static_assert(sizeof(Method)==sizeof(void *));
    LOAD(subtype,CMFormatDescriptionGetMediaSubType);
    LOAD(dimensions,CMVideoFormatDescriptionGetPresentationDimensions);
    LOAD(image,CMSampleBufferGetImageBuffer);
    LOAD(stamp,CMSampleBufferGetPresentationTimeStamp);
    LOAD(lock,CVPixelBufferLockBaseAddress);
    LOAD(unlock,CVPixelBufferUnlockBaseAddress);
    LOAD(planes,CVPixelBufferGetPlaneCount);
    LOAD(width,CVPixelBufferGetWidthOfPlane);
    LOAD(height,CVPixelBufferGetHeightOfPlane);
    LOAD(stride,CVPixelBufferGetBytesPerRowOfPlane);
    LOAD(format,CVPixelBufferGetPixelFormatType);
    LOAD(base,CVPixelBufferGetBaseAddressOfPlane);
    LOAD(allocate,CVPixelBufferPoolCreatePixelBuffer);
    // Missing colour metadata must not disable encoding on older systems.
    void *copy=dlsym(RTLD_DEFAULT,"CVBufferCopyAttachment");
    memcpy(&api.copy_attachment,&copy,sizeof(copy));
#undef LOAD
    api.finish=finish;
    api.available=CLS("AVAssetReader") && CLS("AVAssetWriter") &&
        CLS("AVAssetReaderTrackOutput") && CLS("AVAssetWriterInputPixelBufferAdaptor") &&
        wd_constant("AVMediaTypeVideo") && wd_constant("AVMediaTypeAudio") &&
        wd_constant("AVFileTypeMPEG4") && wd_constant("AVVideoCodecTypeH264");
}
#endif

static int rotation(Obj track)
{
    WdTransform t=wd_transform_of(track,"preferredTransform");
    // Reject arbitrary affine and mirrored transforms instead of silently
    // stretching a clip or turning a front-camera recording inside out.
    static const int forms[][4]={{1,0,0,1},{0,1,-1,0},{-1,0,0,-1},{0,-1,1,0}};
    for (int i=0;i<4;i++) {
        const int *m=forms[i];
        if (fabs(t.a-m[0])<0.0001 && fabs(t.b-m[1])<0.0001 &&
            fabs(t.c-m[2])<0.0001 && fabs(t.d-m[3])<0.0001) return i*90;
    }
    return -1;
}

static double seconds(MediaTime t)
{
    return t.scale>0 && (t.flags&1) && !(t.flags&28) && !t.epoch ? (double)t.value/t.scale : NAN;
}

static Obj track_of(Obj asset,bool audio)
{
    Obj type=wd_constant(audio ? "AVMediaTypeAudio" : "AVMediaTypeVideo");
    return GET(A1(Obj,asset,"tracksWithMediaType:",Obj,type),"firstObject");
}

static Obj description_of(Obj track) { return GET(GET(track,"formatDescriptions"),"firstObject"); }

bool wd_av_probe(const char *file,WdMovie *movie)
{
#ifdef __APPLE__
    static pthread_once_t once=PTHREAD_ONCE_INIT;
    if (pthread_once(&once,load)) return false;
#endif
    if (!api.available || !movie || !file || file[0]!='/') return false;
    // Do not hand a playlist or arbitrary remote reference to AVURLAsset.
    FILE *stream=fopen(file,"rb");
    if (!stream) return false;
    unsigned char head[12];
    bool iso=fread(head,1,sizeof(head),stream)==sizeof(head) && !memcmp(head+4,"ftyp",4);
    fclose(stream);
    if (!iso) return false;
    Obj pool=NEW("NSAutoreleasePool");
    Obj asset=wd_media_asset(file);
    Obj video=track_of(asset,false),audio=track_of(asset,true),format=description_of(video);
    bool ok=false;
    if (asset && format && !A0(bool,asset,"hasProtectedContent")) {
        Extent shown=api.dimensions(format,1,1),natural=api.dimensions(format,0,1);
        double length=seconds(wd_duration(asset));
        int turn=rotation(video);
        Obj hdr=wd_constant("AVMediaCharacteristicContainsHDRVideo");
        Obj sound=description_of(audio);
        if (turn>=0 && length>0 && length<=86400.0 && natural.w>=2 && natural.h>=2 &&
            natural.w<=4096 && natural.h<=4096 && natural.w==floor(natural.w) && natural.h==floor(natural.h)) {
            *movie=(WdMovie){.video=true,.audio=audio!=nullptr,.h264=api.subtype(format)==AVC,
                .aac=sound && api.subtype(sound)==AAC,.ms=(uint64_t)(length*1000+0.5),
                .w=(int)(turn%180 ? natural.h : natural.w),.h=(int)(turn%180 ? natural.w : natural.h),
                .turn=turn,.anamorphic=shown.w!=natural.w || shown.h!=natural.h,
                .hdr=hdr && A1(bool,video,"hasMediaCharacteristic:",Obj,hdr)};
            ok=movie->ms>0;
        }
    }
    wd_drop(pool);
    return ok;
}

static Obj number(long n) { return A1(Obj,CLS("NSNumber"),"numberWithLong:",long,n); }

static bool set(Obj dictionary,const char *constant,Obj value)
{
    Obj key=wd_constant(constant);
    if (!dictionary || !key || !value) return false;
    A2(void,dictionary,"setObject:forKey:",Obj,value,Obj,key);
    return true;
}

static Obj video_settings(int width,int height)
{
    Obj video=GET(CLS("NSMutableDictionary"),"dictionary");
    Obj compression=GET(CLS("NSMutableDictionary"),"dictionary");
    long bits=(long)width*height*7;
    if (bits<2000000) bits=2000000;
    if (bits>60000000) bits=60000000;
    if (!set(video,"AVVideoCodecKey",wd_constant("AVVideoCodecTypeH264")) ||
        !set(video,"AVVideoWidthKey",number(width)) || !set(video,"AVVideoHeightKey",number(height)) ||
        !set(compression,"AVVideoAverageBitRateKey",number(bits)) ||
        !set(compression,"AVVideoMaxKeyFrameIntervalKey",number(48)) ||
        !set(compression,"AVVideoAllowFrameReorderingKey",A1(Obj,CLS("NSNumber"),"numberWithBool:",bool,false)) ||
        !set(video,"AVVideoCompressionPropertiesKey",compression)) return nullptr;
    return video;
}

typedef struct {
    Obj input,output;
    bool ended;
    unsigned count;
} Stream;

typedef struct {
    WdExport *job;
    const WdMovie *before;
    Obj reader,writer,adaptor;
    Stream video,audio;
    WdUpscale *filter;
    uint8_t *rotated,*scaled;
    size_t packed;
    double last;
} Render;

static bool attach(Render *r,Stream *s,Obj track,Obj read,Obj write)
{
    bool audio=s==&r->audio;
    Obj type=wd_constant(audio ? "AVMediaTypeAudio" : "AVMediaTypeVideo");
    Obj hint=audio ? description_of(track) : nullptr;
    if (!track || (audio && !hint) || (!audio && (!read || !write))) return false;
    s->output=A2(Obj,CLS("AVAssetReaderTrackOutput"),"assetReaderTrackOutputWithTrack:outputSettings:",
                 Obj,track,Obj,read);
    s->input=A3(Obj,CLS("AVAssetWriterInput"),"assetWriterInputWithMediaType:outputSettings:sourceFormatHint:",
                Obj,type,Obj,write,Obj,hint);
    if (!s->output || !s->input || !A1(bool,r->reader,"canAddOutput:",Obj,s->output) ||
        !A1(bool,r->writer,"canAddInput:",Obj,s->input)) return false;
    FLAG(s->output,"setAlwaysCopiesSampleData:",false);
    PUT(r->reader,"addOutput:",s->output);
    PUT(r->writer,"addInput:",s->input);
    return true;
}

static bool open_writer(Render *r,const char *file,const char *dest)
{
    WdExport *j=r->job;
    Obj asset=wd_media_asset(file),url=wd_file_url(dest);
    if (!asset || !url) return false;
    r->reader=A2(Obj,CLS("AVAssetReader"),"assetReaderWithAsset:error:",Obj,asset,Obj *,nullptr);
    r->writer=A3(Obj,CLS("AVAssetWriter"),"assetWriterWithURL:fileType:error:",
                 Obj,url,Obj,wd_constant("AVFileTypeMPEG4"),Obj *,nullptr);
    Obj source=GET(CLS("NSMutableDictionary"),"dictionary");
    Obj target=GET(CLS("NSMutableDictionary"),"dictionary");
    if (!r->reader || !r->writer || !set(source,"kCVPixelBufferPixelFormatTypeKey",number(NV12)) ||
        !set(target,"kCVPixelBufferPixelFormatTypeKey",number(NV12)) ||
        !set(target,"kCVPixelBufferWidthKey",number(j->width)) ||
        !set(target,"kCVPixelBufferHeightKey",number(j->height)) ||
        !attach(r,&r->video,track_of(asset,false),source,video_settings(j->width,j->height))) return false;
    if (r->before->audio) {
        if (!attach(r,&r->audio,track_of(asset,true),nullptr,nullptr)) return false;
    } else r->audio.ended=true;
    r->adaptor=A2(Obj,CLS("AVAssetWriterInputPixelBufferAdaptor"),
                  "assetWriterInputPixelBufferAdaptorWithAssetWriterInput:sourcePixelBufferAttributes:",
                  Obj,r->video.input,Obj,target);
    if (!r->adaptor || !A0(bool,r->writer,"startWriting")) return false;
    MediaTime zero={0,1,1,0};
    A1(void,r->writer,"startSessionAtSourceTime:",MediaTime,zero);
    return A0(bool,r->reader,"startReading");
}

static bool compatible(Obj frame,int w,int h)
{
    if (!frame || api.format(frame)!=NV12 || api.planes(frame)!=2) return false;
    for (size_t i=0;i<2;++i) {
        size_t pitch=api.stride(frame,i);
        if (api.width(frame,i)!=(size_t)(w>>i) || api.height(frame,i)!=(size_t)(h>>i) ||
            pitch<(size_t)w || pitch>65536) return false;
    }
    return true;
}

static WdMatrix matrix_of(Obj source,int w,int h)
{
    WdMatrix matrix=(w>=1280 || h>576) ? WD_BT709 : WD_BT601;
    if (!api.copy_attachment) return matrix;
    Obj key=wd_constant("kCVImageBufferYCbCrMatrixKey");
    Obj tag=key ? api.copy_attachment(source,key,nullptr) : nullptr;
    if (tag) {
        const char *names[]={"kCVImageBufferYCbCrMatrix_ITU_R_601_4",
                             "kCVImageBufferYCbCrMatrix_ITU_R_709_2",
                             "kCVImageBufferYCbCrMatrix_ITU_R_2020"};
        for (int i=0;i<3;i++) {
            Obj name=wd_constant(names[i]);
            if (name && A1(bool,tag,"isEqual:",Obj,name)) { matrix=(WdMatrix)i; break; }
        }
        oc.release_cf(tag);
    }
    return matrix;
}

static bool scale_frame(Render *r,Obj source)
{
    const WdMovie *m=r->before;
    int w=m->w,h=m->h;
    if (m->turn%180) { w=m->h; h=m->w; }
    if (!compatible(source,w,h) || api.lock(source,1)) return false;
    const uint8_t *y=api.base(source,0),*uv=api.base(source,1);
    size_t stride=api.stride(source,0);
    bool ok=y && uv && stride==api.stride(source,1);
    if (ok && m->turn) {
        ok=wd_rotate_nv12(y,uv,stride,w,h,m->turn,r->rotated,(size_t)w*h*3/2);
        y=r->rotated;
        uv=y+w*h;
        stride=m->w;
    }
    if (ok) ok=wd_upscale_nv12(r->filter,y,uv,stride,r->scaled,r->packed);
    if (ok && r->job->comparison && !atomic_load(&r->job->cancel)) {
        int width=r->job->width,height=r->job->height;
        WdPixels frames[]={{y,uv,stride,m->w,m->h},
                           {r->scaled,r->scaled+width*height,(size_t)width,width,height}};
        ok=wd_compare_nv12(frames,matrix_of(source,w,h),false,r->job->comparison);
    }
    return !api.unlock(source,1) && ok;
}

static bool read_frame(Render *r,const char *file)
{
    Obj asset=wd_media_asset(file),track=track_of(asset,false);
    if (!asset || !track || r->job->sample>2) return false;
    r->reader=A2(Obj,CLS("AVAssetReader"),"assetReaderWithAsset:error:",Obj,asset,Obj *,nullptr);
    Obj source=GET(CLS("NSMutableDictionary"),"dictionary");
    if (!r->reader || !set(source,"kCVPixelBufferPixelFormatTypeKey",number(NV12))) return false;
    Obj output=A2(Obj,CLS("AVAssetReaderTrackOutput"),"assetReaderTrackOutputWithTrack:outputSettings:",
                  Obj,track,Obj,source);
    if (!output || !A1(bool,r->reader,"canAddOutput:",Obj,output)) return false;
    FLAG(output,"setAlwaysCopiesSampleData:",false);
    PUT(r->reader,"addOutput:",output);
    int64_t ms=(int64_t)wd_export_time(r->before->ms,r->job->sample);
    WdTimeRange range={{ms,1000,1,0},{(int64_t)r->before->ms-ms,1000,1,0}};
    A1(void,r->reader,"setTimeRange:",WdTimeRange,range);
    if (atomic_load(&r->job->cancel) || !A0(bool,r->reader,"startReading")) return false;
    Obj sample=GET(output,"copyNextSampleBuffer");
    if (!sample) return false;
    bool ok=!atomic_load(&r->job->cancel) && scale_frame(r,api.image(sample));
    oc.release_cf(sample);
    return ok && !atomic_load(&r->job->cancel);
}

static bool append_frame(Render *r,Obj sample)
{
    MediaTime stamp=api.stamp(sample);
    double time=seconds(stamp);
    if (!isfinite(time) || time<0 || time<=r->last || time*1000>r->before->ms+334 ||
        !scale_frame(r,api.image(sample))) return false;
    Obj frame=nullptr,pool=GET(r->adaptor,"pixelBufferPool");
    if (!pool || api.allocate(nullptr,pool,&frame) || !frame) return false;
    int width=r->job->width,height=r->job->height;
    bool ok=false;
    if (compatible(frame,width,height) && !api.lock(frame,0)) {
        uint8_t *dst[2]={api.base(frame,0),api.base(frame,1)};
        ok=dst[0] && dst[1];
        for (size_t plane=0;ok && plane<2;plane++) {
            size_t stride=api.stride(frame,plane);
            uint8_t *start=r->scaled+(plane ? width*height : 0);
            for (int i=0;i<(height>>plane);i++) memcpy(dst[plane]+i*stride,start+i*width,width);
        }
        if (api.unlock(frame,0)) ok=false;
    }
    if (ok && !atomic_load(&r->job->cancel))
        ok=A2(bool,r->adaptor,"appendPixelBuffer:withPresentationTime:",Obj,frame,MediaTime,stamp);
    else ok=false;
    oc.release_cf(frame);
    if (!ok) return false;
    r->last=time;
    int progress=(int)(time*1000000/r->before->ms);
    atomic_store(&r->job->permille,progress>990 ? 990 : progress);
    return true;
}

static bool pump(Render *r,Stream *s,bool *moved)
{
    if (s->ended || !A0(bool,s->input,"isReadyForMoreMediaData")) return true;
    *moved=true;
    Obj sample=GET(s->output,"copyNextSampleBuffer");
    if (!sample) {
        long status=A0(long,r->reader,"status");
        if (status!=READING && status!=COMPLETE) return false;
        ACTION(s->input,"markAsFinished");
        s->ended=true;
        return s->count!=0;
    }
    bool ok=s==&r->video ? append_frame(r,sample) : A1(bool,s->input,"appendSampleBuffer:",Obj,sample);
    oc.release_cf(sample);
    if (ok) s->count++;
    return ok;
}

static bool transcode(Render *r)
{
    unsigned blocked=0;
    while (!r->video.ended || !r->audio.ended) {
        if (atomic_load(&r->job->cancel) || A0(long,r->writer,"status")!=WRITING) return false;
        bool moved=false;
        Obj pool=NEW("NSAutoreleasePool");
        // Interleave on demand. A full input never holds up the other
        // track and no unbounded list of decoded frames is retained.
        bool ok=pump(r,&r->video,&moved) && pump(r,&r->audio,&moved);
        wd_drop(pool);
        if (!ok) return false;
        if (moved) blocked=0;
        else {
            if (++blocked>6000) return false;
            nanosleep(&(struct timespec){.tv_nsec=5000000},nullptr);
        }
    }
    if (atomic_load(&r->job->cancel)) return false;
    MediaTime end={(int64_t)r->before->ms,1000,1,0};
    A1(void,r->writer,"endSessionAtSourceTime:",MediaTime,end);
    return api.finish(r->writer);
}

bool wd_av_encode(WdExport *job,const WdMovie *before,const char *input,const char *output)
{
    if (!api.available || !job || !before || !before->ms || (before->audio && !before->aac) ||
        !input || (job->comparison ? output!=nullptr : !output) || atomic_load(&job->cancel)) return false;
    Obj pool=NEW("NSAutoreleasePool");
    Render r={.job=job,.before=before,.last=-1,.packed=(size_t)job->width*job->height*3/2};
    r.filter=wd_upscale_new(before->w,before->h,job->width,job->height,job->detail);
    if (r.filter) {
        r.scaled=malloc(r.packed);
        if (before->turn) r.rotated=malloc((size_t)before->w*before->h*3/2);
    }
    bool ok=r.filter && r.scaled && (!before->turn || r.rotated);
    if (ok) ok=job->comparison ? read_frame(&r,input) : open_writer(&r,input,output) && transcode(&r);
    if (!ok || job->comparison) {
        if (r.reader && A0(long,r.reader,"status")==READING) ACTION(r.reader,"cancelReading");
        if (r.writer && A0(long,r.writer,"status")==WRITING) ACTION(r.writer,"cancelWriting");
    }
    wd_upscale_free(r.filter);
    free(r.rotated);
    free(r.scaled);
    wd_drop(pool);
    return ok;
}
