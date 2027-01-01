#include "audio.h"
#include "stream.h"
#include "com.h"
#include "pcm_clock.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <stdlib.h>

// A negative request prepares only the decoder. A positive request is
// the actual playback volume. Zero closes both decoder and endpoint.
enum { WAIT_FOR_CUE=-1 };
struct WdAudio {
    HANDLE source, notify, change, ready, thread;
    WdChannel *shared;
    volatile LONG requested, stopping;
    alignas(8) volatile LONG64 origin;
};

typedef struct {
    IMFSourceReader *reader;
    IMFSample *sample;
    IMFMediaBuffer *buffer;
    IAudioClient *client;
    IAudioRenderClient *render;
    int16_t *pcm,*block;
    UINT32 rate, channels, frames, available;
    int64_t at, cursor;
    WdPcmClock timeline;
    WdMp4Edit edit;
    bool end, started;
} Stream;

static void state(WdAudio *a,WdSound sound,HRESULT error)
{
    WdChannel *c=a->shared;
    InterlockedExchange(&c->sound_error,error);
    if (InterlockedExchange(&c->sound,sound)!=(LONG)sound) SetEvent(a->notify);
}

static void release_sample(Stream *s)
{
    if (s->pcm) IMFMediaBuffer_Unlock(s->buffer);
    s->pcm=nullptr;
    s->available=0;
    WD_RELEASE_COM(s->buffer);
    WD_RELEASE_COM(s->sample);
}

static void close_stream(Stream *s)
{
    if (s->started) {
        IAudioClient_Stop(s->client);
        IAudioClient_Reset(s->client);
    }
    WD_RELEASE_COM(s->render);
    WD_RELEASE_COM(s->client);
    release_sample(s);
    WD_RELEASE_COM(s->reader);
    free(s->block);
}

// Use an independent file position on the already validated file. Never expose
// the video's reader to audio seeks, and never open audio for a thumbnail.
static HRESULT decoder(Stream *s,HANDLE file)
{
    HRESULT hr;
    HANDLE copy=ReOpenFile(file,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,FILE_FLAG_SEQUENTIAL_SCAN);
    if (copy==INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
    const DWORD track=MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    IMFByteStream *bytes=nullptr;
    IMFMediaType *native=nullptr,*type=nullptr,*actual=nullptr;
    GUID guid;
    UINT32 bits;
    WdMkvAudio timing;
    WD_TRY(wd_stream_pcm(copy,&bytes,&timing));
    s->timeline.delay=timing.delay;
    WD_TRY(MFCreateSourceReaderFromByteStream(bytes,nullptr,&s->reader));
    WD_TRY(IMFSourceReader_SetStreamSelection(s->reader,MF_SOURCE_READER_ALL_STREAMS,FALSE));
    hr=IMFSourceReader_GetNativeMediaType(s->reader,track,0,&native);
    if (hr==MF_E_INVALIDSTREAMNUMBER || hr==MF_E_NO_MORE_TYPES) { hr=S_FALSE; goto cleanup; }
    if (FAILED(hr)) goto cleanup;
    WD_TRY(IMFMediaType_GetGUID(native,&MF_MT_SUBTYPE,&guid));
    WD_REQUIRE(IsEqualGUID(&guid,&MFAudioFormat_AAC) || IsEqualGUID(&guid,&MFAudioFormat_Opus) ||
               IsEqualGUID(&guid,&MFAudioFormat_Vorbis),MF_E_INVALIDMEDIATYPE);
    WD_TRY(IMFSourceReader_SetStreamSelection(s->reader,track,TRUE));
    WD_TRY(MFCreateMediaType(&type));
    WD_TRY(IMFMediaType_SetGUID(type,&MF_MT_MAJOR_TYPE,&MFMediaType_Audio));
    WD_TRY(IMFMediaType_SetGUID(type,&MF_MT_SUBTYPE,&MFAudioFormat_PCM));
    WD_TRY(IMFMediaType_SetUINT32(type,&MF_MT_AUDIO_BITS_PER_SAMPLE,16));
    WD_TRY(IMFSourceReader_SetCurrentMediaType(s->reader,track,nullptr,type));
    WD_TRY(IMFSourceReader_GetCurrentMediaType(s->reader,track,&actual));
    WD_TRY(IMFMediaType_GetUINT32(actual,&MF_MT_AUDIO_SAMPLES_PER_SECOND,&s->rate));
    WD_TRY(IMFMediaType_GetUINT32(actual,&MF_MT_AUDIO_NUM_CHANNELS,&s->channels));
    WD_TRY(IMFMediaType_GetUINT32(actual,&MF_MT_AUDIO_BITS_PER_SAMPLE,&bits));
    WD_REQUIRE(bits==16 && s->channels>=1 && s->channels<=2 && s->rate>=8000 && s->rate<=96000,
               MF_E_INVALIDMEDIATYPE);
    if (IsEqualGUID(&guid,&MFAudioFormat_AAC)) {
        WdMp4Edit edit=wd_stream_audio_edit(file);
        if (edit.rate==s->rate) s->edit=edit;
    }
cleanup:
    WD_RELEASE_COM(type);
    WD_RELEASE_COM(actual);
    WD_RELEASE_COM(native);
    WD_RELEASE_COM(bytes);
    CloseHandle(copy);
    return hr;
}

static HRESULT output(Stream *s,HANDLE ready)
{
    HRESULT hr;
    IMMDeviceEnumerator *devices=nullptr;
    IMMDevice *device=nullptr;
    WAVEFORMATEX fmt={.wFormatTag=WAVE_FORMAT_PCM,.nChannels=(WORD)s->channels,
        .nSamplesPerSec=s->rate,.nAvgBytesPerSec=s->rate*s->channels*2,
        .nBlockAlign=(WORD)(s->channels*2),.wBitsPerSample=16};
    DWORD flags=AUDCLNT_STREAMFLAGS_EVENTCALLBACK|AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|
                AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY|AUDCLNT_STREAMFLAGS_NOPERSIST;
    WD_TRY(CoCreateInstance(&CLSID_MMDeviceEnumerator,nullptr,CLSCTX_INPROC_SERVER,
                            &IID_IMMDeviceEnumerator,(void **)&devices));
    WD_TRY(IMMDeviceEnumerator_GetDefaultAudioEndpoint(devices,eRender,eMultimedia,&device));
    WD_TRY(IMMDevice_Activate(device,&IID_IAudioClient,CLSCTX_INPROC_SERVER,nullptr,(void **)&s->client));
    WD_TRY(IAudioClient_Initialize(s->client,AUDCLNT_SHAREMODE_SHARED,flags,40*WD_MS_100NS,0,&fmt,nullptr));
    WD_TRY(IAudioClient_GetBufferSize(s->client,&s->frames));
    WD_REQUIRE(s->frames && s->frames<=s->rate,E_UNEXPECTED);
    s->block=calloc(s->frames*s->channels,sizeof(int16_t));
    WD_REQUIRE(s->block,E_OUTOFMEMORY);
    WD_TRY(IAudioClient_SetEventHandle(s->client,ready));
    WD_TRY(IAudioClient_GetService(s->client,&IID_IAudioRenderClient,(void **)&s->render));
cleanup:
    WD_RELEASE_COM(device);
    WD_RELEASE_COM(devices);
    return hr;
}

static int64_t ticks_to_frames(int64_t ticks,UINT rate)
{
    return ticks/WD_SECOND*rate+(ticks%WD_SECOND)*rate/WD_SECOND;
}

static HRESULT read_sample(Stream *s)
{
    DWORD flags=0;
    LONGLONG pts=0;
    HRESULT hr=IMFSourceReader_ReadSample(s->reader,MF_SOURCE_READER_FIRST_AUDIO_STREAM,0,
                                         nullptr,&flags,&pts,&s->sample);
    if (FAILED(hr)) return hr;
    if (flags&(MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED|
               MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED)) return MF_E_INVALIDMEDIATYPE;
    if (flags&MF_SOURCE_READERF_STREAMTICK) s->timeline.running=false;
    if (flags&MF_SOURCE_READERF_ENDOFSTREAM) s->end=true;
    if (!s->sample) return S_FALSE;
    if (pts < -WD_SECOND || pts>3601*WD_SECOND) return MF_E_INVALID_TIMESTAMP;
    hr=IMFSample_ConvertToContiguousBuffer(s->sample,&s->buffer);
    if (FAILED(hr)) return hr;
    DWORD length=0;
    BYTE *data=nullptr;
    hr=IMFMediaBuffer_Lock(s->buffer,&data,nullptr,&length);
    if (FAILED(hr)) return hr;
    s->pcm=(int16_t *)data;
    if (!length || length%(s->channels*2) || length>1024*1024) return MF_E_INVALIDMEDIATYPE;
    s->available=length/(s->channels*2);
    int64_t at=wd_pcm_packet(&s->timeline,s->sample,pts,s->rate,s->available);
    if (s->edit.duration) {
        // The Windows MP4 source exposes a full AAC packet at time zero
        // even when an edit marks it as priming. Match the first audible
        // sample to the video origin and trim the final padding. A negative
        // initial timestamp already includes a decoder's pre-roll.
        if (pts<0) s->edit.skip=0;
        int64_t nearest=(at*s->rate+(at<0 ? -WD_SECOND/2 : WD_SECOND/2))/WD_SECOND;
        s->at=nearest-s->edit.skip;
        int64_t usable=(int64_t)s->edit.duration-s->at;
        if (usable<=0) {
            release_sample(s);
            s->end=true;
            return S_FALSE;
        }
        if (usable<=s->available) {
            s->available=(UINT32)usable;
            s->end=true;
        }
    } else s->at=ticks_to_frames(at,s->rate);
    return S_OK;
}

static HRESULT seek(Stream *s,int64_t offset)
{
    release_sample(s);
    s->end=false;
    s->timeline.running=false;
    s->cursor=ticks_to_frames(offset,s->rate);
    PROPVARIANT position={.vt=VT_I8};
    position.hVal.QuadPart=offset;
    return IMFSourceReader_SetCurrentPosition(s->reader,&GUID_NULL,&position);
}

// Place samples on the video timeline, trimming seek pre-roll and filling
// timestamp gaps with silence. Never hold a WASAPI buffer while waiting on I/O.
static HRESULT mix(Stream *s,WdAudio *a,UINT frames,int64_t heard_at)
{
    int16_t *dest=s->block;
    UINT left=frames;
    unsigned attempts=0,blanks=0,decoded=0;
    uint64_t envelope=(uint64_t)InterlockedCompareExchange64(&a->shared->envelope,0,0);
    if (!envelope && a->shared->gain!=WD_UNITY) InterlockedExchange(&a->shared->gain,WD_UNITY);
    while (left && !a->stopping && a->requested>0) {
        if (!s->available && !s->end) {
            // Seeking may land at the preceding cluster. At 2.5 ms per
            // Opus packet a valid two-second pre-roll needs 800 reads.
            // Allow up to six seconds of useful short packets, with
            // separate limits for empty reads and total work.
            if (++attempts>256 && (attempts>2560 || decoded>6*s->rate+frames || !s->timeline.delay))
                return MF_E_INVALIDMEDIATYPE;
            HRESULT hr=read_sample(s);
            if (FAILED(hr)) return hr;
            if (hr==S_FALSE) {
                if (++blanks>256) return MF_E_INVALIDMEDIATYPE;
                continue;
            }
            decoded+=s->available;
        }
        UINT n=left;
        if (!s->available || s->at>s->cursor+1) {
            if (s->available && s->at-s->cursor<n) n=(UINT)(s->at-s->cursor);
            memset(dest,0,n*s->channels*sizeof(*dest));
        } else {
            if (s->at+1<s->cursor) {
                int64_t skip=s->cursor-s->at;
                if (skip>=s->available) { release_sample(s); continue; }
                s->pcm+=skip*s->channels;
                s->available-=(UINT)skip;
                s->at+=skip;
            }
            if (s->available<n) n=s->available;
            LONG requested=a->requested;
            if (requested<=0) return S_FALSE;
            unsigned volume=(unsigned)requested;
            if (envelope) {
                int64_t start=heard_at+(frames-left)*WD_SECOND/s->rate;
                int64_t stop=heard_at+(frames-left+n)*WD_SECOND/s->rate;
                unsigned first=wd_channel_gain(envelope,start),after=wd_channel_gain(envelope,stop);
                wd_pcm_ramp(dest,s->pcm,n,s->channels,volume,first,after);
                InterlockedExchange(&a->shared->gain,(LONG)after);
            } else wd_pcm_gain(dest,s->pcm,n*s->channels,volume);
            s->at+=n;
            s->pcm+=n*s->channels;
            s->available-=n;
            if (!s->available) release_sample(s);
        }
        s->cursor+=n;
        dest+=n*s->channels;
        left-=n;
    }
    return left ? S_FALSE : S_OK;
}

static HRESULT align_audio(Stream *s,int64_t previous,int64_t origin,int64_t offset,UINT32 padding)
{
    int64_t target=ticks_to_frames(offset,s->rate)+padding;
    int64_t lag=target-s->cursor;
    if (previous==origin && llabs(lag)<=s->rate/8) return S_OK;
    // A slow seek can return to the same early cluster over and over.
    // For a small forward correction, consume only the remaining packets
    // from our current decoder. A changed origin or a backwards jump
    // still requires a real seek, even if the offset is almost unchanged.
    bool forward=previous==origin && lag>0 && lag<=2*s->rate;
    if (!forward && (previous || offset>WD_SECOND/4)) {
        HRESULT hr=seek(s,offset);
        if (FAILED(hr)) return hr;
    }
    // The next sample in the queue is heard after the current padding.
    s->cursor=target;
    return S_OK;
}

static HRESULT render(Stream *s,WdAudio *a)
{
    HRESULT hr=decoder(s,a->source);
#ifdef WD_CLOCK_TEST
    WdTimings *test=a->shared->mode==WD_MODE_TEST ? (WdTimings *)(a->shared+1) : nullptr;
    if (test && hr==S_OK) InterlockedExchange64(&test->decoder_ms,(LONG64)wd_clock_ms());
#endif
    // Keep the file reader asleep until the video is visible. A muted,
    // covered or discarded layer must release it without opening WASAPI.
    while (a->requested==WAIT_FOR_CUE && !a->stopping)
        if (WaitForSingleObject(a->change,INFINITE)!=WAIT_OBJECT_0) return E_FAIL;
    if (a->requested<=0 || a->stopping) return S_OK;
    if (hr!=S_OK) return hr;
    state(a,WD_SOUND_OPENING,S_OK);
    hr=output(s,a->ready);
    if (FAILED(hr)) return hr;
#ifdef WD_CLOCK_TEST
    if (test) InterlockedExchange64(&test->endpoint_ms,(LONG64)wd_clock_ms());
#endif
    int64_t last=0;
    unsigned stale=0;
    HANDLE events[]={a->change,a->ready};
    while (!a->stopping && a->requested>0) {
        UINT32 padding;
        hr=IAudioClient_GetCurrentPadding(s->client,&padding);
        if (FAILED(hr)) return hr;
        if (padding>s->frames) return E_UNEXPECTED;
        int64_t origin=InterlockedCompareExchange64(&a->origin,0,0);
        int64_t offset=wd_clock()-origin;
        if (offset<0) offset=0;
        hr=align_audio(s,last,origin,offset,padding);
        if (FAILED(hr)) return hr;
        last=origin;
        UINT32 frames=s->frames-padding;
        if (frames) {
            hr=mix(s,a,frames,wd_clock()+padding*WD_SECOND/s->rate);
            if (FAILED(hr)) return hr;
            if (hr==S_FALSE || a->stopping || a->requested<=0) return S_OK;
            // Seeking or looping while mix() was reading invalidates the
            // entire buffer. Never queue that sound on the new timeline.
            if (origin!=InterlockedCompareExchange64(&a->origin,0,0)) continue;
            if (stale<2 && ticks_to_frames(wd_clock()-origin,s->rate)>s->cursor+s->rate/8) {
                ++stale;
                continue;
            }
            stale=0;
            BYTE *out=nullptr;
            hr=IAudioRenderClient_GetBuffer(s->render,frames,&out);
            if (FAILED(hr)) return hr;
            memcpy(out,s->block,frames*s->channels*sizeof(int16_t));
            hr=IAudioRenderClient_ReleaseBuffer(s->render,frames,0);
            if (FAILED(hr)) return hr;
            if (!s->started) {
                hr=IAudioClient_Start(s->client);
                if (FAILED(hr)) return hr;
                s->started=true;
#ifdef WD_CLOCK_TEST
                if (test) InterlockedExchange64(&test->first_audio_ms,(LONG64)wd_clock_ms());
#endif
                state(a,WD_SOUND_PLAYING,S_OK);
            }
            InterlockedExchangeAdd64(&a->shared->audio_frames,frames);
        }
        DWORD reason=WaitForMultipleObjects(WD_LEN(events),events,FALSE,3000);
        if (reason!=WAIT_OBJECT_0 && reason!=WAIT_OBJECT_0+1) return AUDCLNT_E_DEVICE_INVALIDATED;
    }
    return S_OK;
}

static DWORD WINAPI run_audio(void *data)
{
    WdAudio *a=data;
    HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if (FAILED(init)) {
        state(a,WD_SOUND_ERROR,init);
        return 1;
    }
    bool recovered=false;
    while (!a->stopping && WaitForSingleObject(a->change,INFINITE)==WAIT_OBJECT_0) {
        if (a->stopping) break;
        if (!a->requested) {
            recovered=false;
            state(a,WD_SOUND_OFF,S_OK);
            continue;
        }
        if (a->requested>0) state(a,WD_SOUND_OPENING,S_OK);
        Stream stream={};
        HRESULT hr=render(&stream,a);
        close_stream(&stream);
#ifdef WD_CLOCK_TEST
        if (a->shared->mode==WD_MODE_TEST)
            InterlockedExchange64(&((WdTimings *)(a->shared+1))->decoder_closed_ms,(LONG64)wd_clock_ms());
#endif
        if (a->requested<=0 || a->stopping) state(a,WD_SOUND_OFF,S_OK);
        else if (hr==S_FALSE) state(a,WD_SOUND_MISSING,S_OK);
        else if (FAILED(hr)) {
            state(a,WD_SOUND_ERROR,hr);
            // Recover a disconnected default output once, without polling.
            if (hr==AUDCLNT_E_DEVICE_INVALIDATED && !recovered) {
                recovered=true;
                WaitForSingleObject(a->change,650);
                if (!a->stopping) SetEvent(a->change);
            }
        }
    }
    CoUninitialize();
    return 0;
}

void wd_audio_update(WdAudio **slot,HANDLE file,WdChannel *shared,HANDLE status,
                     int64_t origin,WdAudioRoute route)
{
    LONG volume=route==WD_AUDIO_DROP ? 0 : shared->volume;
    if (volume<0 || volume>100 || shared->mode==WD_MODE_PREVIEW) volume=0;
    if (volume && route==WD_AUDIO_PREPARE) volume=WAIT_FOR_CUE;
    WdAudio *a=*slot;
    if (!a && !volume) return;
    if (!a) {
        a=calloc(1,sizeof(*a));
        if (a) {
            a->source=file;
            a->shared=shared;
            a->notify=status;
            a->ready=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            a->change=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            if (a->ready && a->change) a->thread=CreateThread(nullptr,0,run_audio,a,0,nullptr);
        }
        if (!a || !a->thread) {
            wd_audio_close(a);
            InterlockedExchange(&shared->sound_error,E_OUTOFMEMORY);
            InterlockedExchange(&shared->sound,WD_SOUND_ERROR);
            SetEvent(status);
            return;
        }
        *slot=a;
    }
    InterlockedExchange64(&a->origin,origin);
    LONG old=InterlockedExchange(&a->requested,volume);
    if (old!=volume && (old<=0 || volume<=0)) SetEvent(a->change);
}

void wd_audio_close(WdAudio *a)
{
    if (!a) return;
    if (a->thread) {
        InterlockedExchange(&a->stopping,TRUE);
        SetEvent(a->change);
        WaitForSingleObject(a->thread,INFINITE);
        CloseHandle(a->thread);
    }
    if (a->ready) CloseHandle(a->ready);
    if (a->change) CloseHandle(a->change);
    free(a);
}
