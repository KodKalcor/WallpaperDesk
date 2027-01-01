#include "scale_job.h"
#include "frame_pool.h"
#include "stream.h"
#include "com.h"
#include "pcm_clock.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdlib.h>

// Media Foundation runs only in the per-export DeskVideo process. Its input
// is the same pinned local file as playback. It never writes to the original.
typedef struct {
    WdEncode *task;
    WdComparison *pair;
    IMFSourceReader *reader;
    IMFSinkWriter *writer;
    IMFByteStream *output;
    IMFMediaType *source;
    IMFSample *first;
    DWORD video_index;
    int64_t origin;
    WdUpscale *filter;
    WdFramePool *buffers;
    DWORD video,audio;
    WdPcmClock timeline;
    WdMp4Edit edit;
    UINT written,limit;
    UINT sample_rate,channels;
    UINT width,height,x,y,rotation;
    UINT color[4];
    UINT64 rate;
    int64_t frame_time;
    DWORD input_bytes,output_bytes;
    BYTE *copy,*rotated;
} Encoder;

static const GUID *const color[]={&MF_MT_VIDEO_NOMINAL_RANGE,&MF_MT_YUV_MATRIX,
                                  &MF_MT_VIDEO_PRIMARIES,&MF_MT_TRANSFER_FUNCTION};

static HRESULT layout(Encoder *p)
{
    WdSource *s=&p->task->source;
    IMFMediaType *type=nullptr;
    HRESULT hr;
    UINT64 size;
    GUID format;
    WD_TRY(IMFSourceReader_GetCurrentMediaType(p->reader,MF_SOURCE_READER_FIRST_VIDEO_STREAM,&type));
    WD_TRY(IMFMediaType_GetGUID(type,&MF_MT_SUBTYPE,&format));
    WD_REQUIRE(IsEqualGUID(&format,&MFVideoFormat_NV12),WD_E_FORMAT);
    WD_TRY(IMFMediaType_GetUINT64(type,&MF_MT_FRAME_SIZE,&size));
    p->width=(UINT)(size>>32);
    p->height=(UINT)size;
    UINT w=p->rotation%180 ? s->height : s->width;
    UINT h=p->rotation%180 ? s->width : s->height;
    WD_REQUIRE(w && h && p->width>=w && p->height>=h && p->width<=4096 && p->height<=4096 &&
               !((p->width|p->height)&1),WD_E_FORMAT);
    p->x=p->y=0;
    MFVideoArea area={};
    UINT bytes=0;
    if (SUCCEEDED(IMFMediaType_GetBlob(type,&MF_MT_MINIMUM_DISPLAY_APERTURE,(BYTE *)&area,sizeof(area),&bytes)) ||
        SUCCEEDED(IMFMediaType_GetBlob(p->source,&MF_MT_MINIMUM_DISPLAY_APERTURE,(BYTE *)&area,sizeof(area),&bytes))) {
        WD_REQUIRE(bytes==sizeof(area) && !area.OffsetX.fract && !area.OffsetY.fract &&
                   area.OffsetX.value>=0 && area.OffsetY.value>=0,WD_E_FORMAT);
        p->x=(UINT)area.OffsetX.value;
        p->y=(UINT)area.OffsetY.value;
    }
    WD_REQUIRE(p->x+w<=p->width && p->y+h<=p->height && !((p->x|p->y)&1),WD_E_FORMAT);
    p->input_bytes=p->width*p->height*3/2;
    // Use the same specification for the encoder and the two comparison
    // images. Some sources only expose their VUI fields after decoding.
    const UINT defaults[]={MFNominalRange_16_235,p->height>=720 ? MFVideoTransferMatrix_BT709 :
                           MFVideoTransferMatrix_BT601,MFVideoPrimaries_BT709,MFVideoTransFunc_709};
    for (unsigned i=0;i<WD_LEN(color);i++) {
        UINT value=0;
        if (FAILED(IMFMediaType_GetUINT32(type,color[i],&value)) || !value)
            IMFMediaType_GetUINT32(p->source,color[i],&value);
        p->color[i]=value ? value : defaults[i];
    }
    free(p->copy);
    p->copy=malloc(p->input_bytes);
    WD_REQUIRE(p->copy,E_OUTOFMEMORY);
cleanup:
    WD_RELEASE_COM(type);
    return hr;
}

static HRESULT video_type(Encoder *p,bool encoded,IMFMediaType **out)
{
    IMFMediaType *type=nullptr;
    WdEncode *t=p->task;
    HRESULT hr;
    WD_TRY(MFCreateMediaType(&type));
    WD_TRY(IMFMediaType_SetGUID(type,&MF_MT_MAJOR_TYPE,&MFMediaType_Video));
    WD_TRY(IMFMediaType_SetGUID(type,&MF_MT_SUBTYPE,encoded ? &MFVideoFormat_H264 : &MFVideoFormat_NV12));
    WD_TRY(IMFMediaType_SetUINT32(type,&MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive));
    WD_TRY(IMFMediaType_SetUINT64(type,&MF_MT_FRAME_SIZE,((UINT64)t->width<<32)|t->height));
    WD_TRY(IMFMediaType_SetUINT64(type,&MF_MT_FRAME_RATE,p->rate));
    WD_TRY(IMFMediaType_SetUINT64(type,&MF_MT_PIXEL_ASPECT_RATIO,0x100000001ull));
    for (unsigned i=0;i<WD_LEN(color);i++)
        WD_TRY(IMFMediaType_SetUINT32(type,color[i],p->color[i]));
    if (encoded) {
        WD_TRY(IMFMediaType_SetUINT32(type,&MF_MT_AVG_BITRATE,t->bitrate));
        WD_TRY(IMFMediaType_SetUINT32(type,&MF_MT_MPEG2_PROFILE,100)); // H.264 High
    } else {
        WD_TRY(IMFMediaType_SetUINT32(type,&MF_MT_DEFAULT_STRIDE,t->width));
        WD_TRY(IMFMediaType_SetUINT32(type,&MF_MT_SAMPLE_SIZE,p->output_bytes));
        WD_TRY(IMFMediaType_SetUINT32(type,&MF_MT_FIXED_SIZE_SAMPLES,TRUE));
        WD_TRY(IMFMediaType_SetUINT32(type,&MF_MT_ALL_SAMPLES_INDEPENDENT,TRUE));
    }
    *out=type;
    return S_OK;
cleanup:
    WD_RELEASE_COM(type);
    return hr;
}

static HRESULT configure_video(Encoder *p)
{
    HRESULT hr;
    WdEncode *t=p->task;
    DWORD track=MF_SOURCE_READER_FIRST_VIDEO_STREAM;
    IMFMediaType *decoded=nullptr,*output=nullptr,*input=nullptr;
    WD_TRY(IMFSourceReader_SetStreamSelection(p->reader,track,TRUE));
    WD_TRY(IMFSourceReader_GetNativeMediaType(p->reader,track,0,&p->source));
    WD_TRY(IMFMediaType_GetUINT64(p->source,&MF_MT_FRAME_RATE,&p->rate));
    WD_REQUIRE((UINT)(p->rate>>32) && (UINT)p->rate,WD_E_FORMAT);
    p->frame_time=WD_SECOND*(UINT)p->rate/(UINT)(p->rate>>32);
    IMFMediaType_GetUINT32(p->source,&MF_MT_VIDEO_ROTATION,&p->rotation);
    WD_REQUIRE(p->rotation<=270 && p->rotation%90==0,WD_E_FORMAT);
    WD_TRY(MFCreateMediaType(&decoded));
    WD_TRY(IMFMediaType_SetGUID(decoded,&MF_MT_MAJOR_TYPE,&MFMediaType_Video));
    WD_TRY(IMFMediaType_SetGUID(decoded,&MF_MT_SUBTYPE,&MFVideoFormat_NV12));
    WD_TRY(IMFSourceReader_SetCurrentMediaType(p->reader,track,nullptr,decoded));
    // All tracks have already been selected so early audio stays queued.
    for (int i=0;i<64 && !p->first;i++) {
        DWORD flags=0;
        WD_TRY(IMFSourceReader_ReadSample(p->reader,track,0,&p->video_index,&flags,&p->origin,&p->first));
        WD_REQUIRE(!(flags&(MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_ENDOFSTREAM)),WD_E_VIDEO);
    }
    WD_REQUIRE(p->first && p->origin>=-WD_SECOND && p->origin<=3602*WD_SECOND,WD_E_VIDEO);
    WD_TRY(layout(p));
    if (p->rotation) {
        p->rotated=malloc((size_t)t->source.width*t->source.height*3/2);
        WD_REQUIRE(p->rotated,E_OUTOFMEMORY);
    }
    p->output_bytes=t->width*t->height*3/2;
    p->filter=wd_upscale_new(t->source.width,t->source.height,(int)t->width,(int)t->height,t->detail);
    WD_REQUIRE(p->filter,E_OUTOFMEMORY);
    if (p->pair) goto cleanup;
    WD_TRY(video_type(p,true,&output));
    WD_TRY(IMFSinkWriter_AddStream(p->writer,output,&p->video));
    WD_TRY(video_type(p,false,&input));
    WD_TRY(IMFSinkWriter_SetInputMediaType(p->writer,p->video,input,nullptr));
cleanup:
    WD_RELEASE_COM(decoded);
    WD_RELEASE_COM(input);
    WD_RELEASE_COM(output);
    return hr;
}

static HRESULT configure_audio(Encoder *p)
{
    DWORD track=MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    IMFMediaType *native=nullptr,*pcm=nullptr,*aac=nullptr,*actual=nullptr;
    HRESULT hr=IMFSourceReader_GetNativeMediaType(p->reader,track,0,&native);
    if (hr==MF_E_INVALIDSTREAMNUMBER || hr==MF_E_NO_MORE_TYPES) return S_OK;
    if (FAILED(hr)) return hr;
    GUID guid;
    WD_TRY(IMFMediaType_GetGUID(native,&MF_MT_SUBTYPE,&guid));
    p->task->audio=true;
    if (IsEqualGUID(&guid,&MFAudioFormat_AAC)) {
        // MP4 AAC is already suitable for the destination. Do not incur an
        // extra lossy generation or change the timestamps of its packets.
        WD_TRY(IMFSinkWriter_AddStream(p->writer,native,&p->audio));
        WD_TRY(IMFSinkWriter_SetInputMediaType(p->writer,p->audio,native,nullptr));
        p->task->passthrough=true;
        goto cleanup;
    }
    WD_TRY(MFCreateMediaType(&pcm));
    WD_TRY(IMFMediaType_SetGUID(pcm,&MF_MT_MAJOR_TYPE,&MFMediaType_Audio));
    WD_TRY(IMFMediaType_SetGUID(pcm,&MF_MT_SUBTYPE,&MFAudioFormat_PCM));
    WD_TRY(IMFMediaType_SetUINT32(pcm,&MF_MT_AUDIO_BITS_PER_SAMPLE,16));
    WD_TRY(IMFSourceReader_SetCurrentMediaType(p->reader,track,nullptr,pcm));
    WD_TRY(IMFSourceReader_GetCurrentMediaType(p->reader,track,&actual));
    UINT rate,channels,bits;
    WD_TRY(IMFMediaType_GetUINT32(actual,&MF_MT_AUDIO_SAMPLES_PER_SECOND,&rate));
    WD_TRY(IMFMediaType_GetUINT32(actual,&MF_MT_AUDIO_NUM_CHANNELS,&channels));
    WD_TRY(IMFMediaType_GetUINT32(actual,&MF_MT_AUDIO_BITS_PER_SAMPLE,&bits));
    WD_REQUIRE((channels==1 || channels==2) && bits==16 && rate>=8000 && rate<=96000,WD_E_MEDIA);
    p->sample_rate=rate;
    p->channels=channels;
    WD_TRY(MFCreateMediaType(&aac));
    WD_TRY(IMFMediaType_SetGUID(aac,&MF_MT_MAJOR_TYPE,&MFMediaType_Audio));
    WD_TRY(IMFMediaType_SetGUID(aac,&MF_MT_SUBTYPE,&MFAudioFormat_AAC));
    WD_TRY(IMFMediaType_SetUINT32(aac,&MF_MT_AUDIO_SAMPLES_PER_SECOND,rate==44100 ? 44100 : 48000));
    WD_TRY(IMFMediaType_SetUINT32(aac,&MF_MT_AUDIO_NUM_CHANNELS,channels));
    WD_TRY(IMFMediaType_SetUINT32(aac,&MF_MT_AUDIO_BITS_PER_SAMPLE,16));
    WD_TRY(IMFMediaType_SetUINT32(aac,&MF_MT_AUDIO_AVG_BYTES_PER_SECOND,24000));
    WD_TRY(IMFSinkWriter_AddStream(p->writer,aac,&p->audio));
    WD_TRY(IMFSinkWriter_SetInputMediaType(p->writer,p->audio,actual,nullptr));
cleanup:
    WD_RELEASE_COM(native);
    WD_RELEASE_COM(pcm);
    WD_RELEASE_COM(actual);
    WD_RELEASE_COM(aac);
    return hr;
}

static HRESULT frame(Encoder *p,IMFSample *sample,int64_t timestamp)
{
    WdEncode *t=p->task;
    IMFMediaBuffer *input=nullptr,*buffer=nullptr;
    IMF2DBuffer *planar=nullptr;
    IMFSample *output=nullptr;
    BYTE *data=nullptr,*dest=nullptr;
    DWORD length=0;
    int64_t duration=0;
    HRESULT hr;
    WD_TRY(IMFSample_ConvertToContiguousBuffer(sample,&input));
    const BYTE *source;
    if (SUCCEEDED(IMFMediaBuffer_QueryInterface(input,&IID_IMF2DBuffer,(void **)&planar))) {
        WD_TRY(IMF2DBuffer_GetContiguousLength(planar,&length));
        WD_REQUIRE(length==p->input_bytes,WD_E_FORMAT);
        WD_TRY(IMF2DBuffer_ContiguousCopyTo(planar,p->copy,length));
        source=p->copy;
    } else {
        WD_TRY(IMFMediaBuffer_Lock(input,&data,nullptr,&length));
        WD_REQUIRE(length==p->input_bytes,WD_E_FORMAT);
        source=data;
    }
    const BYTE *y=source+p->width*p->y+p->x;
    const BYTE *uv=source+p->width*(p->height+p->y/2)+p->x;
    UINT stride=p->width;
    if (p->rotation) {
        int w=t->source.width,h=t->source.height;
        WD_REQUIRE(wd_rotate_nv12(y,uv,stride,p->rotation%180 ? h : w,p->rotation%180 ? w : h,
                                  p->rotation,p->rotated,(size_t)w*h*3/2),WD_E_FORMAT);
        y=p->rotated;
        uv=y+w*h;
        stride=(UINT)w;
    }
    WD_TRY(p->pair ? MFCreateMemoryBuffer(p->output_bytes,&buffer) :
                      wd_frame_buffer(&p->buffers,p->output_bytes,&buffer));
    WD_TRY(IMFMediaBuffer_Lock(buffer,&dest,&length,nullptr));
    WD_REQUIRE(wd_upscale_nv12(p->filter,y,uv,stride,dest,length),WD_E_FORMAT);
    if (p->pair) {
        WdPixels views[]={{y,uv,stride,t->source.width,t->source.height},
                          {dest,dest+t->width*t->height,t->width,(int)t->width,(int)t->height}};
        UINT tag=p->color[1];
        WdMatrix matrix=tag==MFVideoTransferMatrix_BT709 ? WD_BT709 :
            tag==MFVideoTransferMatrix_BT2020_10 || tag==MFVideoTransferMatrix_BT2020_12 ?
            WD_BT2020 : WD_BT601;
        WD_REQUIRE(wd_compare_nv12(views,matrix,p->color[0]==MFNominalRange_0_255,p->pair),WD_E_FORMAT);
        t->sample_ms=(unsigned)(timestamp/WD_MS_100NS);
        InterlockedIncrement(&t->frames);
        goto cleanup;
    }
    IMFMediaBuffer_Unlock(buffer);
    dest=nullptr;
    WD_TRY(IMFMediaBuffer_SetCurrentLength(buffer,p->output_bytes));
    WD_TRY(MFCreateSample(&output));
    WD_TRY(IMFSample_AddBuffer(output,buffer));
    if (FAILED(IMFSample_GetSampleDuration(sample,&duration)) || duration<=0) duration=p->frame_time;
    WD_TRY(IMFSample_SetSampleDuration(output,duration));
    WD_TRY(IMFSample_SetSampleTime(output,timestamp));
    WD_TRY(IMFSinkWriter_WriteSample(p->writer,p->video,output));
    InterlockedIncrement(&t->frames);
    if (t->source.duration>0 && timestamp>=0 && timestamp<=t->source.duration)
        InterlockedExchange(&t->progress,(LONG)(timestamp*985/t->source.duration));
cleanup:
    if (data) IMFMediaBuffer_Unlock(input);
    if (dest) IMFMediaBuffer_Unlock(buffer);
    WD_RELEASE_COM(planar);
    WD_RELEASE_COM(input);
    WD_RELEASE_COM(buffer);
    WD_RELEASE_COM(output);
    return hr;
}

static bool exported_read(void *context,uint64_t offset,void *dst,size_t bytes)
{
    IMFByteStream *stream=context;
    ULONG got=0;
    return bytes<=MAXDWORD && SUCCEEDED(IMFByteStream_SetCurrentPosition(stream,offset)) &&
           SUCCEEDED(IMFByteStream_Read(stream,dst,(ULONG)bytes,&got)) && got==bytes;
}

// The MP4 sink does not copy an AAC edit list. Restore a verified trim on
// the same exclusively created temporary stream, before publishing it.
static HRESULT finish_audio(IMFByteStream *output,WdMp4Edit edit,bool required)
{
    QWORD length=0;
    HRESULT hr=IMFByteStream_Flush(output);
    if (FAILED(hr)) return hr;
    if (FAILED(IMFByteStream_GetLength(output,&length))) return required ? WD_E_MEDIA : S_OK;
    WdMp4Input file={output,length,exported_read};
    WdMp4Patch patch=wd_mp4_restore_edit(file,edit);
    if (!patch.data) return required ? WD_E_MEDIA : S_OK;
    ULONG wrote=0;
    WD_TRY(IMFByteStream_SetCurrentPosition(output,patch.offset));
    WD_TRY(IMFByteStream_Write(output,patch.data,patch.size,&wrote));
    WD_REQUIRE(wrote==patch.size,HRESULT_FROM_WIN32(ERROR_WRITE_FAULT));
    WD_TRY(IMFByteStream_Flush(output));
cleanup:
    free(patch.data);
    return hr;
}

static HRESULT slice_pcm(IMFSample *sample,DWORD offset,DWORD bytes)
{
    IMFMediaBuffer *buffer=nullptr,*tail=nullptr;
    HRESULT hr;
    WD_TRY(IMFSample_ConvertToContiguousBuffer(sample,&buffer));
    WD_TRY(MFCreateMediaBufferWrapper(buffer,offset,bytes-offset,&tail));
    WD_TRY(IMFMediaBuffer_SetCurrentLength(tail,bytes-offset));
    WD_TRY(IMFSample_RemoveAllBuffers(sample));
    WD_TRY(IMFSample_AddBuffer(sample,tail));
cleanup:
    WD_RELEASE_COM(tail);
    WD_RELEASE_COM(buffer);
    return hr;
}

enum { AAC_BLOCK=1024 };

// Keep the encoder clock in complete samples. Its first half-window does
// not preserve the start of PCM. Encode one silent packet first, then use
// a verified edit to skip that packet when presenting the finished file.
static HRESULT write_pcm(Encoder *p,IMFSample *sample,UINT frames)
{
    HRESULT hr;
    int64_t start=(p->written*WD_SECOND+p->sample_rate/2)/p->sample_rate;
    p->written+=frames;
    int64_t end=(p->written*WD_SECOND+p->sample_rate/2)/p->sample_rate;
    WD_TRY(IMFSample_SetSampleTime(sample,start));
    WD_TRY(IMFSample_SetSampleDuration(sample,end-start));
    WD_TRY(IMFSinkWriter_WriteSample(p->writer,p->audio,sample));
cleanup:
    return hr;
}

static HRESULT write_silence(Encoder *p,UINT frames)
{
    DWORD length=frames*p->channels*sizeof(int16_t);
    IMFSample *sample=nullptr;
    IMFMediaBuffer *buffer=nullptr;
    BYTE *data=nullptr;
    HRESULT hr;
    WD_TRY(MFCreateSample(&sample));
    WD_TRY(MFCreateMemoryBuffer(length,&buffer));
    WD_TRY(IMFMediaBuffer_Lock(buffer,&data,nullptr,nullptr));
    memset(data,0,length);
    WD_TRY(IMFMediaBuffer_Unlock(buffer));
    WD_TRY(IMFMediaBuffer_SetCurrentLength(buffer,length));
    WD_TRY(IMFSample_AddBuffer(sample,buffer));
    WD_TRY(write_pcm(p,sample,frames));
cleanup:
    WD_RELEASE_COM(sample);
    WD_RELEASE_COM(buffer);
    return hr;
}

static HRESULT timed_pcm(Encoder *p,IMFSample *sample,int64_t at,UINT stride,UINT frames)
{
    int64_t first=(at*p->sample_rate+(at<0 ? -WD_SECOND/2 : WD_SECOND/2))/WD_SECOND;
    int64_t cursor=p->written-AAC_BLOCK;
    if (cursor>=p->limit || first>=p->limit || first+frames<=cursor) return S_FALSE;
    HRESULT hr;
    // Preserve gaps in the source explicitly. A simple MP4 edit requires
    // an unbroken time table with exactly 1,024 samples in each AAC packet.
    while (first>cursor) {
        WD_REQUIRE(!InterlockedCompareExchange(&p->task->cancel,0,0),HRESULT_FROM_WIN32(ERROR_CANCELLED));
        UINT silence=(UINT)(first-cursor);
        if (silence>8192) silence=8192;
        WD_TRY(write_silence(p,silence));
        cursor+=silence;
    }
    UINT skip=(UINT)(cursor-first);
    UINT count=frames-skip;
    if (count>p->limit-cursor) count=(UINT)(p->limit-cursor);
    if (count!=frames) WD_TRY(slice_pcm(sample,skip*stride,(skip+count)*stride));
    WD_TRY(write_pcm(p,sample,count));
cleanup:
    return hr;
}

static HRESULT audio_packet(Encoder *p,IMFSample *sample,int64_t pts)
{
    // Native AAC packets and their timing pass through intact.
    if (p->task->passthrough) return IMFSinkWriter_WriteSample(p->writer,p->audio,sample);
    HRESULT hr;
    DWORD bytes=0;
    WD_TRY(IMFSample_GetTotalLength(sample,&bytes));
    UINT stride=p->channels*sizeof(int16_t);
    WD_REQUIRE(stride && bytes && !(bytes%stride) && bytes<=1024*1024 &&
               pts>=-WD_SECOND && pts<=3602*WD_SECOND,WD_E_MEDIA);
    int64_t at=wd_pcm_packet(&p->timeline,sample,pts,p->sample_rate,bytes/stride);
    if (p->written) return timed_pcm(p,sample,at,stride,bytes/stride);
    if (p->timeline.delay && at<0) {
        // The AAC writer drops whole negative-time packets. Give it only
        // the decoded PCM that is audible at and after presentation zero.
        uint64_t skip=(uint64_t)((-at*p->sample_rate+WD_SECOND/2)/WD_SECOND);
        if (skip>=bytes/stride) return S_FALSE;
        if (skip) WD_TRY(slice_pcm(sample,(DWORD)skip*stride,bytes));
        at=0;
    }
    WD_TRY(IMFSample_SetSampleTime(sample,at));
    WD_TRY(IMFSample_SetSampleDuration(sample,p->timeline.next-at));
    WD_TRY(IMFSinkWriter_WriteSample(p->writer,p->audio,sample));
cleanup:
    return hr;
}

static HRESULT iterate(Encoder *p)
{
    IMFSample *sample=nullptr;
    IMFMediaType *type=nullptr;
    WdEncode *t=p->task;
    HRESULT hr=S_OK;
    bool video=true,audio=t->audio;
    DWORD v=p->video_index,a=MAXDWORD;
    unsigned audio_packets=0;
    int64_t last=0;
    WD_TRY(frame(p,p->first,0));
    WD_RELEASE_COM(p->first);
    while (video || audio) {
        WD_REQUIRE(!InterlockedCompareExchange(&t->cancel,0,0),HRESULT_FROM_WIN32(ERROR_CANCELLED));
        DWORD index,flags;
        LONGLONG pts=0;
        // Changing stream selection at EOF can invalidate the Matroska
        // reader while it still has a final Opus packet in flight. Leave
        // both selections alone and explicitly drain the remaining track.
        DWORD selected=MF_SOURCE_READER_ANY_STREAM;
        if (!audio) selected=v;
        else if (!video) selected=a==MAXDWORD ? MF_SOURCE_READER_FIRST_AUDIO_STREAM : a;
        WD_TRY(IMFSourceReader_ReadSample(p->reader,selected,0,&index,&flags,&pts,&sample));
        WD_REQUIRE(!(flags&MF_SOURCE_READERF_ERROR) && index!=MAXDWORD,WD_E_VIDEO);
        if (index!=v && index!=a) {
            GUID major;
            WD_TRY(IMFSourceReader_GetCurrentMediaType(p->reader,index,&type));
            WD_TRY(IMFMediaType_GetMajorType(type,&major));
            WD_RELEASE_COM(type);
            if (IsEqualGUID(&major,&MFMediaType_Audio) && a==MAXDWORD && audio) a=index;
            else { hr=WD_E_FORMAT; goto cleanup; }
        }
        if (index==v && (flags&MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)) WD_TRY(layout(p));
        if (index==a && (flags&(MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED|
                               MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))) {
            // The AAC writer's input format is fixed for this export.
            hr=WD_E_FORMAT;
            goto cleanup;
        }
        if (index==a && (flags&MF_SOURCE_READERF_STREAMTICK)) p->timeline.running=false;
        if (sample) {
            if (index==v) {
                // Some MP4 decoders expose the reordering delay of the
                // original GOP as the first PTS. Start at its first picture
                // just like playback, preserving all subsequent intervals.
                WD_REQUIRE(pts>=p->origin && pts<=(int64_t)3602*WD_SECOND,WD_E_VIDEO);
                pts-=p->origin;
                WD_REQUIRE(pts>last && pts<=t->source.duration+WD_SECOND,WD_E_VIDEO);
                WD_TRY(frame(p,sample,pts));
                last=pts;
            } else {
                WD_TRY(audio_packet(p,sample,pts));
                if (hr==S_OK) audio_packets++;
            }
            WD_RELEASE_COM(sample);
        }
        if (flags&MF_SOURCE_READERF_ENDOFSTREAM) {
            if (index==v) video=false;
            else audio=false;
        }
    }
    WD_REQUIRE(t->frames && (!t->audio || audio_packets),WD_E_MEDIA);
    InterlockedExchange(&t->progress,990);
    WD_TRY(IMFSinkWriter_Finalize(p->writer));
    if (t->passthrough && audio_packets && p->edit.packets==audio_packets)
        WD_TRY(finish_audio(p->output,p->edit,false));
    if (p->written) {
        WdMp4Edit generated={p->sample_rate,(p->written+AAC_BLOCK-1)/AAC_BLOCK,AAC_BLOCK,p->written-AAC_BLOCK};
        WD_TRY(finish_audio(p->output,generated,true));
    }
cleanup:
    WD_RELEASE_COM(type);
    WD_RELEASE_COM(sample);
    return hr;
}

static HRESULT compare_frame(Encoder *p)
{
    WdEncode *t=p->task;
    int64_t target=t->source.duration*t->sample/100;
    if (!target) return frame(p,p->first,0);
    PROPVARIANT start={.vt=VT_I8};
    start.hVal.QuadPart=target;
    IMFSample *sample=nullptr,*previous=nullptr;
    int64_t before=0;
    HRESULT hr;
    if (target<p->frame_time) {
        previous=p->first;
        p->first=nullptr;
    } else {
        WD_RELEASE_COM(p->first);
        WD_TRY(IMFSourceReader_SetCurrentPosition(p->reader,&GUID_NULL,&start));
    }
    // A seek can land at the preceding keyframe. Only pass the picture
    // covering the selected time through the actual export filter. The
    // next presentation timestamp resolves held variable-rate pictures.
    for (int i=0;i<3600;i++) {
        DWORD flags=0;
        int64_t pts=0;
        WD_REQUIRE(!InterlockedCompareExchange(&t->cancel,0,0),HRESULT_FROM_WIN32(ERROR_CANCELLED));
        WD_TRY(IMFSourceReader_ReadSample(p->reader,p->video_index,0,nullptr,&flags,&pts,&sample));
        WD_REQUIRE(!(flags&MF_SOURCE_READERF_ERROR),WD_E_VIDEO);
        if (flags&MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) WD_TRY(layout(p));
        if (sample) {
            WD_REQUIRE(pts>=-WD_SECOND && pts<=3602*WD_SECOND,WD_E_VIDEO);
            pts-=p->origin;
            if (previous && pts>target+1000) {
                hr=frame(p,previous,before);
                goto cleanup;
            }
            if (pts>=0 && pts>=target-1000) {
                hr=frame(p,sample,pts);
                goto cleanup;
            }
            if (pts>=0) {
                WD_RELEASE_COM(previous);
                previous=sample;
                before=pts;
                sample=nullptr;
            }
            WD_RELEASE_COM(sample);
        }
        if (flags&MF_SOURCE_READERF_ENDOFSTREAM) {
            hr=previous ? frame(p,previous,before) : WD_E_VIDEO;
            goto cleanup;
        }
    }
    hr=WD_E_VIDEO;
cleanup:
    WD_RELEASE_COM(previous);
    WD_RELEASE_COM(sample);
    return hr;
}

static HRESULT encode(WdEncode *task,WdComparison *pair)
{
    int w,h;
    if (task->abi!=WD_ENCODE_ABI || task->source.kind!=WD_VIDEO || task->source.id<=0 ||
        task->source.duration<=0 || task->source.duration>WD_SCALE_MAX_TIME ||
        task->source.path[WD_PATH-1] || task->temporary[WD_PATH-1] ||
        !wd_scale_dimensions(task->source.width,task->source.height,task->target,&w,&h) ||
        (unsigned)task->detail>=WD_DETAIL_COUNT || w!=(int)task->width || h!=(int)task->height ||
        !task->bitrate || task->bitrate>60000000 || task->sample>99 ||
        (task->sample!=0)!=(pair!=nullptr) || (pair && task->temporary[0])) return E_INVALIDARG;
    Encoder p={.task=task,.pair=pair};
    HANDLE file;
    HRESULT hr=wd_source_file(&task->source,&file);
    if (FAILED(hr)) return hr;
    IMFAttributes *attrs=nullptr;
    IMFByteStream *bytes=nullptr,*sink=nullptr;
    WdMkvAudio timing={};
    if (pair) WD_TRY(wd_stream(file,&bytes,nullptr));
    else WD_TRY(wd_stream_pcm(file,&bytes,&timing));
    p.timeline.delay=timing.delay;
    WD_TRY(MFCreateSourceReaderFromByteStream(bytes,nullptr,&p.reader));
    WD_TRY(IMFSourceReader_SetStreamSelection(p.reader,MF_SOURCE_READER_ALL_STREAMS,FALSE));
    if (pair) {
        WD_TRY(configure_video(&p));
        hr=compare_frame(&p);
        goto cleanup;
    }
    hr=IMFSourceReader_SetStreamSelection(p.reader,MF_SOURCE_READER_FIRST_AUDIO_STREAM,TRUE);
    if (FAILED(hr) && hr!=MF_E_INVALIDSTREAMNUMBER && hr!=MF_E_NO_MORE_TYPES) goto cleanup;
    if (SUCCEEDED(hr)) p.edit=wd_stream_audio_edit(file);
    bool editable=p.edit.packets || timing.delay;
    MF_FILE_ACCESSMODE mode=editable ? MF_ACCESSMODE_READWRITE : MF_ACCESSMODE_WRITE;
    WD_TRY(MFCreateFile(mode,MF_OPENMODE_FAIL_IF_EXIST,MF_FILEFLAGS_NONE,
                        task->temporary,&p.output));
    InterlockedExchange(&task->created,1);
    // Finalize closes the sink. Keep the underlying file open until its
    // sample table has been checked and the edit has been restored.
    if (editable) WD_TRY(MFCreateMFByteStreamWrapper(p.output,&sink));
    WD_TRY(MFCreateAttributes(&attrs,2));
    WD_TRY(IMFAttributes_SetUINT32(attrs,&MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS,TRUE));
    WD_TRY(IMFAttributes_SetGUID(attrs,&MF_TRANSCODE_CONTAINERTYPE,&MFTranscodeContainerType_MPEG4));
    WD_TRY(MFCreateSinkWriterFromURL(nullptr,sink ? sink : p.output,attrs,&p.writer));
    WD_TRY(configure_video(&p));
    WD_TRY(configure_audio(&p));
    WD_TRY(IMFSinkWriter_BeginWriting(p.writer));
    if (timing.delay && (p.sample_rate==44100 || p.sample_rate==48000)) {
        int64_t end=task->source.duration+WD_SECOND;
        if (end>WD_SCALE_MAX_TIME) end=WD_SCALE_MAX_TIME;
        if (timing.end && timing.end<=task->source.duration+WD_MS_100NS &&
            task->source.duration-timing.end<=WD_SECOND/3) end=timing.end;
        p.limit=(UINT)((end*p.sample_rate+WD_SECOND/2)/WD_SECOND);
        WD_TRY(write_silence(&p,AAC_BLOCK));
    }
    WD_TRY(iterate(&p));
cleanup:
    WD_RELEASE_COM(p.writer);
    WD_RELEASE_COM(sink);
    WD_RELEASE_COM(p.output);
    WD_RELEASE_COM(p.first);
    WD_RELEASE_COM(p.source);
    WD_RELEASE_COM(p.reader);
    WD_RELEASE_COM(attrs);
    WD_RELEASE_COM(bytes);
    wd_frame_pool_release(p.buffers);
    wd_upscale_free(p.filter);
    free(p.copy);
    free(p.rotated);
    CloseHandle(file);
    return hr;
}

int wd_encode_worker(const WCHAR *argument)
{
    WCHAR *end;
    unsigned long long value=wcstoull(argument,&end,10);
    if (!value || value>UINTPTR_MAX || *end) return 2;
    HANDLE map=(HANDLE)(uintptr_t)value;
    WdEncode *task=MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(*task));
    WdComparison *pair=nullptr;
    if (task && task->abi==WD_ENCODE_ABI && task->sample) {
        UnmapViewOfFile(task);
        task=MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(WdFrameRequest));
        if (task) pair=&((WdFrameRequest *)task)->pair;
    }
    CloseHandle(map);
    if (!task) return 2;
    SetPriorityClass(GetCurrentProcess(),BELOW_NORMAL_PRIORITY_CLASS);
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        hr=MFStartup(MF_VERSION,MFSTARTUP_LITE);
        if (SUCCEEDED(hr)) {
            hr=encode(task,pair);
            MFShutdown();
        }
        CoUninitialize();
    }
    task->result=hr;
    UnmapViewOfFile(task);
    return FAILED(hr);
}
