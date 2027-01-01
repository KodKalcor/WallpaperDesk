#include "video.h"
#include "stream.h"
#include "com.h"
#ifdef WD_CLOCK_TEST
#include "clock_gfx.h"
#endif
#include <d3d11_4.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdlib.h>

typedef struct {
    IMFSourceReaderCallback iface;
    LONG refs,flushed;
    HANDLE event;
    HRESULT result;
    DWORD flags;
    LONGLONG pts;
    IMFSample *sample;
    bool trace;
    int64_t delivered;
} Callback;

typedef struct {
    IDXGISwapChain *swap;
    ID3D11Texture2D *target;
    ID3D11VideoProcessorEnumerator *formats;
    ID3D11VideoProcessor *processor;
    ID3D11VideoProcessorOutputView *view;
    ID3D11RenderTargetView *background;
    float color[4];
} VideoPanel;

struct WdVideo {
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    ID3D11VideoDevice *video;
    ID3D11VideoContext *pipeline;
    IMFDXGIDeviceManager *manager;
    IMFSourceReader *reader;
    IMFSample *sample,*candidate;
    Callback *callback;
    VideoPanel panels[WD_MAX_OUTPUTS];
    UINT width, height, numerator, denominator, rotation, matrix, range;
    WdRect visible;
    WdCodec codec;
    unsigned blanks, frames;
    int64_t frame_time, first_time, last_time, epoch, period;
    int64_t seek_target,jump,recover_at,recover_epoch;
    int64_t candidate_time,known_end;
    uint64_t seek_until;
    WdSubmitTime *cost;
    bool pending, startup, matroska, calibrated, buffered;
};

static ULONG STDMETHODCALLTYPE retain(IMFSourceReaderCallback *self)
{
    return InterlockedIncrement(&((Callback *)self)->refs);
}
static ULONG STDMETHODCALLTYPE release(IMFSourceReaderCallback *self)
{
    Callback *cb=(Callback *)self;
    LONG refs=InterlockedDecrement(&cb->refs);
    if (!refs) {
        WD_RELEASE_COM(cb->sample);
        CloseHandle(cb->event);
        free(cb);
    }
    return refs;
}
static HRESULT STDMETHODCALLTYPE query(IMFSourceReaderCallback *self, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=nullptr;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IMFSourceReaderCallback))
        return E_NOINTERFACE;
    retain(self);
    *out=self;
    return S_OK;
}

// One read in flight. The event transfers ownership of the sample to the player thread.
static HRESULT STDMETHODCALLTYPE on_sample(IMFSourceReaderCallback *self, HRESULT result,
    DWORD stream, DWORD flags, LONGLONG pts, IMFSample *sample)
{
    (void)stream;
    Callback *cb=(Callback *)self;
    cb->result=result;
    cb->flags=flags;
    cb->pts=pts;
    if (sample) IMFSample_AddRef(sample);
    cb->sample=sample;
    if (cb->trace) cb->delivered=wd_clock();
    SetEvent(cb->event);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE on_flush(IMFSourceReaderCallback *self,DWORD stream)
{
    (void)stream;
    Callback *cb=(Callback *)self;
    InterlockedExchange(&cb->flushed,1);
    SetEvent(cb->event);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE on_event(IMFSourceReaderCallback *self,DWORD stream,IMFMediaEvent *event)
{
    (void)self; (void)stream; (void)event;
    return S_OK;
}
static IMFSourceReaderCallbackVtbl callbacks = {query,retain,release,on_sample,on_flush,on_event};

void wd_video_close(WdVideo *v)
{
    wd_video_close_timed(v,nullptr);
}

static void discard_lookahead(WdVideo *v)
{
    WD_RELEASE_COM(v->candidate);
    if (v->buffered) {
        WD_RELEASE_COM(v->callback->sample);
        v->buffered=false;
    }
    v->known_end=0;
}

void wd_video_close_timed(WdVideo *v,int64_t *marks)
{
    if (!v) return;
    discard_lookahead(v);
    WD_RELEASE_COM(v->sample);
    if (v->reader && v->callback) {
        // A sample completion can race an asynchronous Flush. The callback
        // holds its own reference until the reader lets it go.
        Callback *cb=v->callback;
        InterlockedExchange(&cb->flushed,0);
        if (SUCCEEDED(IMFSourceReader_Flush(v->reader,MF_SOURCE_READER_FIRST_VIDEO_STREAM))) {
            uint64_t until=GetTickCount64()+200;
            while (!InterlockedCompareExchange(&cb->flushed,0,0)) {
                uint64_t now=GetTickCount64();
                if (now>=until || WaitForSingleObject(cb->event,(DWORD)(until-now))!=WAIT_OBJECT_0) break;
            }
        }
    }
    if (marks) marks[0]=wd_clock();
    WD_RELEASE_COM(v->reader);
    if (marks) marks[1]=wd_clock();
    if (v->callback) release(&v->callback->iface);
    WD_RELEASE_COM(v->manager);
    for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) wd_video_detach(v,i);
    // Let D3D destroy deferred surfaces before the last device reference is
    // released. This is only done when closing the decoder.
    if (v->context) {
        ID3D11DeviceContext_ClearState(v->context);
        ID3D11DeviceContext_Flush(v->context);
    }
    WD_RELEASE_COM(v->pipeline);
    WD_RELEASE_COM(v->video);
    WD_RELEASE_COM(v->context);
    WD_RELEASE_COM(v->device);
    if (marks) marks[2]=wd_clock();
    if (v->startup) MFShutdown();
    if (marks) marks[3]=wd_clock();
    free(v);
}

static HRESULT init_gpu(WdVideo *v,WdGpuMode mode,HMONITOR monitor,WdDecode need,WdGpuInfo *info)
{
    WdGpu gpu;
    HRESULT hr=wd_gpu_create(&gpu,mode,monitor,need);
    if (FAILED(hr)) return hr;
    v->device=gpu.device;
    v->context=gpu.context;
    v->video=gpu.video;
    v->pipeline=gpu.pipeline;
    *info=gpu.info;
    UINT token;
    hr=MFCreateDXGIDeviceManager(&token,&v->manager);
    if (FAILED(hr)) return hr;
    return IMFDXGIDeviceManager_ResetDevice(v->manager,(IUnknown *)v->device,token);
}

static UINT number(IMFMediaType *type, REFGUID key, UINT fallback)
{
    UINT n;
    return SUCCEEDED(IMFMediaType_GetUINT32(type,key,&n)) ? n : fallback;
}

static WdCodec codec_for(REFGUID subtype,UINT profile)
{
    if (IsEqualGUID(subtype,&MFVideoFormat_H264) &&
        (!profile || profile==66 || profile==77 || profile==100 || profile==256)) return WD_H264;
    if (IsEqualGUID(subtype,&MFVideoFormat_HEVC) && profile<=1) return WD_HEVC;
    if (IsEqualGUID(subtype,&MFVideoFormat_VP90) && !profile) return WD_VP9;
    if (IsEqualGUID(subtype,&MFVideoFormat_AV1) && !profile) return WD_AV1;
    return WD_CODEC_UNKNOWN;
}

// An encoded frame may include alignment rows or columns outside the picture.
// Keep the coded size for DXVA, but crop in the original coordinates before rotation.
static bool aperture(IMFMediaType *type,UINT w,UINT h,WdRect *out)
{
    MFVideoArea area={};
    UINT size=0;
    HRESULT hr=IMFMediaType_GetBlob(type,&MF_MT_MINIMUM_DISPLAY_APERTURE,(BYTE *)&area,sizeof(area),&size);
    if (hr==MF_E_ATTRIBUTENOTFOUND) return true;
    if (FAILED(hr) || size!=sizeof(area) || area.OffsetX.fract || area.OffsetY.fract) return false;
    WdRect r={area.OffsetX.value,area.OffsetY.value,area.Area.cx,area.Area.cy};
    if (r.x<0 || r.y<0 || r.w<=0 || r.h<=0 || ((r.x|r.y|r.w|r.h)&1) ||
        (UINT)r.w>w || (UINT)r.h>h || (UINT)r.x>w-(UINT)r.w || (UINT)r.y>h-(UINT)r.h) return false;
    *out=r;
    return true;
}

static HRESULT inspect(WdVideo *v, WdSource *s, IMFMediaType *type)
{
    GUID codec;
    UINT64 size, rate, par;
    if (FAILED(IMFMediaType_GetGUID(type,&MF_MT_SUBTYPE,&codec)) ||
        FAILED(IMFMediaType_GetUINT64(type,&MF_MT_FRAME_SIZE,&size)) ||
        FAILED(IMFMediaType_GetUINT64(type,&MF_MT_FRAME_RATE,&rate))) return WD_E_VIDEO;
    v->width=(UINT)(size>>32);
    v->height=(UINT)size;
    v->numerator=(UINT)(rate>>32);
    v->denominator=(UINT)rate;
    if (!v->width || !v->height || !v->numerator || !v->denominator ||
        (v->width|v->height)&1 || v->width>4096 || v->height>4096 ||
        (uint64_t)v->width*v->height > 4096u*2160u) return WD_E_TOO_BIG;
    if (SUCCEEDED(IMFMediaType_GetUINT64(type,&MF_MT_PIXEL_ASPECT_RATIO,&par)) &&
        (UINT)(par>>32)!=(UINT)par) return WD_E_VIDEO;
    v->rotation=number(type,&MF_MT_VIDEO_ROTATION,0);
    v->matrix=number(type,&MF_MT_YUV_MATRIX,0);
    v->range=number(type,&MF_MT_VIDEO_NOMINAL_RANGE,0);
    UINT mode=number(type,&MF_MT_INTERLACE_MODE,0);
    UINT transfer=number(type,&MF_MT_TRANSFER_FUNCTION,0);
    v->codec=codec_for(&codec,number(type,&MF_MT_MPEG2_PROFILE,0));
    v->visible=(WdRect){0,0,(int)v->width,(int)v->height};
    if ((mode && mode!=MFVideoInterlace_Progressive && mode!=MFVideoInterlace_MixedInterlaceOrProgressive) ||
        !v->codec || !aperture(type,v->width,v->height,&v->visible) ||
        v->rotation%90 || v->rotation>270 ||
        number(type,&MF_MT_VIDEO_PRIMARIES,0)==MFVideoPrimaries_BT2020 ||
        transfer==MFVideoTransFunc_2084 || transfer==MFVideoTransFunc_HLG) return WD_E_VIDEO;
    uint64_t fps1000=((uint64_t)v->numerator*1000+v->denominator/2)/v->denominator;
    if (fps1000<1000 || fps1000>60500) return WD_E_VIDEO;
    v->frame_time=(WD_SECOND*v->denominator+v->numerator/2)/v->numerator;
    s->fps1000=(int)fps1000;
    s->width=v->rotation%180 ? v->visible.h : v->visible.w;
    s->height=v->rotation%180 ? v->visible.w : v->visible.h;
    return S_OK;
}

HRESULT wd_video_open(WdVideo **out,HANDLE file,WdSource *s)
{
    WdGpuInfo info;
    return wd_video_open_on(out,file,s,WD_GPU_DISPLAY,nullptr,&info);
}

static HRESULT open_on(WdVideo **out,HANDLE file,WdSource *s,WdGpuMode mode,
                       HMONITOR monitor,WdGpuInfo *info,WdDecode need,WdDecode *retry)
{
    *out=nullptr;
    WdVideo *v=calloc(1,sizeof(*v));
    if (!v) return E_OUTOFMEMORY;
    HRESULT hr;
    IMFAttributes *attrs=nullptr;
    IMFMediaType *native=nullptr, *output=nullptr;
    IMFByteStream *stream=nullptr;
    PROPVARIANT length={};
    WD_TRY(MFStartup(MF_VERSION,MFSTARTUP_LITE));
    v->startup=true;
    WD_TRY(wd_stream(file,&stream,&v->matroska));
    WD_REQUIRE(SUCCEEDED(init_gpu(v,mode,monitor,need,info)),WD_E_DECODER);
    v->callback=calloc(1,sizeof(Callback));
    WD_REQUIRE(v->callback,E_OUTOFMEMORY);
    *v->callback=(Callback){.iface={&callbacks},.refs=1,.event=CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    WD_REQUIRE(v->callback->event,E_OUTOFMEMORY);
    WD_TRY(MFCreateAttributes(&attrs,5));
    WD_TRY(IMFAttributes_SetUnknown(attrs,&MF_SOURCE_READER_ASYNC_CALLBACK,(IUnknown *)v->callback));
    WD_TRY(IMFAttributes_SetUnknown(attrs,&MF_SOURCE_READER_D3D_MANAGER,(IUnknown *)v->manager));
    WD_TRY(IMFAttributes_SetUINT32(attrs,&MF_SOURCE_READER_DISABLE_DXVA,FALSE));
    WD_TRY(IMFAttributes_SetUINT32(attrs,&MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS,TRUE));
    WD_TRY(IMFAttributes_SetUINT32(attrs,&MF_LOW_LATENCY,TRUE));
    WD_TRY(MFCreateSourceReaderFromByteStream(stream,attrs,&v->reader));
    const DWORD track=MF_SOURCE_READER_FIRST_VIDEO_STREAM;
    WD_TRY(IMFSourceReader_SetStreamSelection(v->reader,MF_SOURCE_READER_ALL_STREAMS,FALSE));
    WD_TRY(IMFSourceReader_SetStreamSelection(v->reader,track,TRUE));
    WD_TRY(IMFSourceReader_GetNativeMediaType(v->reader,track,0,&native));
    WD_TRY(inspect(v,s,native));
    WdDecode actual={v->codec,v->width,v->height};
    if ((need.codec!=actual.codec || need.width!=actual.width || need.height!=actual.height) &&
        !wd_gpu_support(v->video,actual,info)) {
        if (retry) *retry=actual;
        hr=WD_E_DECODER;
        goto cleanup;
    }
    WD_TRY(IMFSourceReader_GetPresentationAttribute(v->reader,MF_SOURCE_READER_MEDIASOURCE,
                                                   &MF_PD_DURATION,&length));
    WD_REQUIRE(length.vt==VT_UI8 && length.uhVal.QuadPart>0 &&
               length.uhVal.QuadPart<=WD_SECOND*3600,WD_E_VIDEO);
    s->duration=wd_stream_duration(file,(int64_t)length.uhVal.QuadPart,v->matroska);
    // The playlist, transitions and in-place seeks share a millisecond
    // clock. Round once here. A one-second edit can be one audio sample
    // shorter in an exported movie, which must not become a 999 ms loop.
    v->period=(s->duration+WD_MS_100NS/2)/WD_MS_100NS*WD_MS_100NS;
    WD_REQUIRE(v->period>0,WD_E_VIDEO);
    s->duration=v->period;
    WD_TRY(MFCreateMediaType(&output));
    WD_TRY(IMFMediaType_SetGUID(output,&MF_MT_MAJOR_TYPE,&MFMediaType_Video));
    WD_TRY(IMFMediaType_SetGUID(output,&MF_MT_SUBTYPE,&MFVideoFormat_NV12));
    WD_TRY(IMFSourceReader_SetCurrentMediaType(v->reader,track,nullptr,output));
    *out=v;
cleanup:
    PropVariantClear(&length);
    WD_RELEASE_COM(output);
    WD_RELEASE_COM(native);
    WD_RELEASE_COM(attrs);
    WD_RELEASE_COM(stream);
    if (FAILED(hr)) wd_video_close(v);
    return hr;
}

HRESULT wd_video_open_on(WdVideo **out,HANDLE file,WdSource *s,
                         WdGpuMode mode,HMONITOR monitor,WdGpuInfo *info)
{
    // Start with the preferred output device. Only open a second reader when
    // the native stream reports a profile or size the first GPU cannot decode.
    WdDecode retry={};
    HRESULT hr=open_on(out,file,s,mode,monitor,info,(WdDecode){},&retry);
    if (!retry.codec) return hr;
    HANDLE next=ReOpenFile(file,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,FILE_FLAG_SEQUENTIAL_SCAN);
    if (next==INVALID_HANDLE_VALUE) return hr;
    hr=open_on(out,next,s,mode,monitor,info,retry,nullptr);
    CloseHandle(next);
    return hr;
}

void wd_video_detach(WdVideo *v,unsigned index)
{
    if (!v || index>=WD_MAX_OUTPUTS) return;
    VideoPanel *screen=&v->panels[index];
    WD_RELEASE_COM(screen->background);
    WD_RELEASE_COM(screen->view);
    WD_RELEASE_COM(screen->processor);
    WD_RELEASE_COM(screen->formats);
    WD_RELEASE_COM(screen->target);
    WD_RELEASE_COM(screen->swap);
    *screen=(VideoPanel){};
}

static HRESULT make_target(WdVideo *v,VideoPanel *screen,HWND window,int width,int height,bool flip)
{
    if (!window) {
        D3D11_TEXTURE2D_DESC desc={.Width=width,.Height=height,.MipLevels=1,.ArraySize=1,
            .Format=DXGI_FORMAT_B8G8R8A8_UNORM,.SampleDesc={1,0},.Usage=D3D11_USAGE_DEFAULT,
            .BindFlags=D3D11_BIND_RENDER_TARGET};
        return ID3D11Device_CreateTexture2D(v->device,&desc,nullptr,&screen->target);
    }
    HRESULT hr;
    IDXGIDevice *device=nullptr;
    IDXGIAdapter *adapter=nullptr;
    IDXGIFactory *factory=nullptr;
    DXGI_SWAP_CHAIN_DESC swap={
        .BufferDesc={.Width=width,.Height=height,.Format=DXGI_FORMAT_B8G8R8A8_UNORM},
        .SampleDesc={1,0}, .BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT,
        .BufferCount=flip ? 2 : 1, .OutputWindow=window, .Windowed=TRUE,
        .SwapEffect=flip ? DXGI_SWAP_EFFECT_FLIP_DISCARD : DXGI_SWAP_EFFECT_DISCARD
    };
    WD_TRY(ID3D11Device_QueryInterface(v->device,&IID_IDXGIDevice,(void **)&device));
    WD_TRY(IDXGIDevice_GetAdapter(device,&adapter));
    WD_TRY(IDXGIAdapter_GetParent(adapter,&IID_IDXGIFactory,(void **)&factory));
    WD_TRY(IDXGIFactory_CreateSwapChain(factory,(IUnknown *)v->device,&swap,&screen->swap));
    IDXGIFactory_MakeWindowAssociation(factory,window,DXGI_MWA_NO_ALT_ENTER|DXGI_MWA_NO_WINDOW_CHANGES);
    WD_TRY(IDXGISwapChain_GetBuffer(screen->swap,0,&IID_ID3D11Texture2D,(void **)&screen->target));
cleanup:
    WD_RELEASE_COM(factory);
    WD_RELEASE_COM(adapter);
    WD_RELEASE_COM(device);
    return hr;
}

HRESULT wd_video_target(WdVideo *v, HWND window, int width, int height, WdFit fit, COLORREF bg)
{
    WdRect area={0,0,width,height};
    return wd_video_panel(v,0,window,area,area,fit,bg);
}

static HRESULT prepare_panel(WdVideo *v,unsigned index,HWND window,WdRect canvas,WdRect panel,
                             WdFit fit,COLORREF bg,bool flip)
{
    int width=panel.w,height=panel.h;
    VideoPanel *screen=&v->panels[index];
    HRESULT hr;
    WD_TRY(make_target(v,screen,window,width,height,flip));
    bool turn=v->rotation%180!=0;
    WdRect area=v->visible;
    WdBlit blit=wd_viewport(turn ? area.h : area.w,turn ? area.w : area.h,fit,canvas,panel);
    // In center/contain mode a panel may consist entirely of the chosen matte.
    if (!blit.target.w) {
        screen->color[0]=GetRValue(bg)/255.f;
        screen->color[1]=GetGValue(bg)/255.f;
        screen->color[2]=GetBValue(bg)/255.f;
        screen->color[3]=1.f;
        WD_TRY(ID3D11Device_CreateRenderTargetView(v->device,(ID3D11Resource *)screen->target,
                                                  nullptr,&screen->background));
        goto cleanup;
    }
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc={
        .InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE,
        .InputFrameRate={v->numerator,v->denominator}, .InputWidth=v->width, .InputHeight=v->height,
        .OutputFrameRate={v->numerator,v->denominator}, .OutputWidth=width, .OutputHeight=height,
        .Usage=D3D11_VIDEO_USAGE_OPTIMAL_SPEED
    };
    WD_TRY(ID3D11VideoDevice_CreateVideoProcessorEnumerator(v->video,&desc,&screen->formats));
    WD_TRY(ID3D11VideoDevice_CreateVideoProcessor(v->video,screen->formats,0,&screen->processor));
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC output={
        .ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D, .Texture2D={0}};
    WD_TRY(ID3D11VideoDevice_CreateVideoProcessorOutputView(v->video,(ID3D11Resource *)screen->target,
                                                         screen->formats,&output,&screen->view));
    WdRect crop=wd_unrotate(area.w,area.h,blit.source,v->rotation);
    crop.x+=area.x;
    crop.y+=area.y;
    WD_REQUIRE(crop.w>0 && crop.h>0,WD_E_VIDEO);
    RECT src=wd_native(crop), dst=wd_native(blit.target);
    D3D11_VIDEO_COLOR fill={.RGBA={GetRValue(bg)/255.f,GetGValue(bg)/255.f,GetBValue(bg)/255.f,1.f}};
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE input={
        .YCbCr_Matrix=v->matrix ? v->matrix==MFVideoTransferMatrix_BT709 : v->height>=720,
        .Nominal_Range=v->range==MFNominalRange_0_255 ? 2 : 1
    };
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb={.Nominal_Range=2};
    ID3D11VideoContext *ctx=v->pipeline;
    ID3D11VideoProcessor *p=screen->processor;
    ID3D11VideoContext_VideoProcessorSetStreamAutoProcessingMode(ctx,p,0,FALSE);
    ID3D11VideoContext_VideoProcessorSetStreamFrameFormat(ctx,p,0,D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    ID3D11VideoContext_VideoProcessorSetStreamSourceRect(ctx,p,0,TRUE,&src);
    ID3D11VideoContext_VideoProcessorSetStreamDestRect(ctx,p,0,TRUE,&dst);
    ID3D11VideoContext_VideoProcessorSetStreamColorSpace(ctx,p,0,&input);
    ID3D11VideoContext_VideoProcessorSetOutputColorSpace(ctx,p,&rgb);
    ID3D11VideoContext_VideoProcessorSetOutputBackgroundColor(ctx,p,FALSE,&fill);
    if (v->rotation) {
        D3D11_VIDEO_PROCESSOR_CAPS caps;
        WD_TRY(ID3D11VideoProcessorEnumerator_GetVideoProcessorCaps(screen->formats,&caps));
        WD_REQUIRE(caps.FeatureCaps&D3D11_VIDEO_PROCESSOR_FEATURE_CAPS_ROTATION,WD_E_VIDEO);
        ID3D11VideoContext_VideoProcessorSetStreamRotation(ctx,p,0,TRUE,
            (D3D11_VIDEO_PROCESSOR_ROTATION)(v->rotation/90));
    }
cleanup:
    if (FAILED(hr)) wd_video_detach(v,index);
    return hr;
}

HRESULT wd_video_panel(WdVideo *v,unsigned index,HWND window,WdRect canvas,WdRect panel,
                       WdFit fit,COLORREF bg)
{
    if (!v || index>=WD_MAX_OUTPUTS || !wd_valid_bitmap((unsigned)panel.w,(unsigned)panel.h) ||
        (unsigned)fit>=WD_FIT_COUNT || v->panels[index].target) return E_INVALIDARG;
    // Each dedicated HWND gets a complete opaque frame on every present. A
    // flip chain avoids an extra copy into the compositor's redirection surface.
    // Retry with blt for drivers/window types that cannot create the chain or
    // expose its back buffer to the hardware video processor.
    HRESULT hr=prepare_panel(v,index,window,canvas,panel,fit,bg,window!=nullptr);
    if (FAILED(hr) && window && SUCCEEDED(ID3D11Device_GetDeviceRemovedReason(v->device))) {
        ID3D11DeviceContext_Flush(v->context);
        hr=prepare_panel(v,index,window,canvas,panel,fit,bg,false);
    }
    return hr;
}

int64_t wd_video_epoch(const WdVideo *v)
{
    return v->epoch;
}

HANDLE wd_video_event(WdVideo *v)
{
    return v->callback->event;
}

void wd_video_trace(WdVideo *v,WdSubmitTime *cost)
{
    v->cost=cost;
    v->callback->trace=cost!=nullptr;
}

int64_t wd_video_delivered(const WdVideo *v)
{
    return v->callback->delivered;
}

HRESULT wd_video_request(WdVideo *v)
{
    if (v->pending) return E_UNEXPECTED;
    if (v->buffered) {
        // The seek already received this sample or EOF. Deliver it once
        // through the normal player event without another decoder read.
        if (v->callback->trace) v->callback->delivered=wd_clock();
        if (!SetEvent(v->callback->event)) return HRESULT_FROM_WIN32(GetLastError());
        v->buffered=false;
        v->pending=true;
        return S_OK;
    }
    // The current surface may still be waiting for presentation. Only the
    // callback owns the next surface until wd_video_take transfers it.
    HRESULT hr=IMFSourceReader_ReadSample(v->reader,MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                         0,nullptr,nullptr,nullptr,nullptr);
    v->pending=SUCCEEDED(hr);
    return hr;
}

int64_t wd_video_position(const WdVideo *v)
{
    // Time on the source stream, independent of how many times it has looped.
    int64_t position=v->last_time-v->epoch;
    return position>0 ? position : 0;
}

int64_t wd_video_frame_end(const WdVideo *v)
{
    if (v->known_end>v->last_time) return v->known_end;
    LONGLONG span;
    if (!v->sample || FAILED(IMFSample_GetSampleDuration(v->sample,&span)) || span<=0 || span>WD_SECOND)
        span=v->frame_time;
    return v->last_time+span;
}

static HRESULT seek(WdVideo *v,int64_t position)
{
    PROPVARIANT start={.vt=VT_I8};
    start.hVal.QuadPart=position;
    HRESULT hr=IMFSourceReader_SetCurrentPosition(v->reader,&GUID_NULL,&start);
    // The last callback may still be returning while the player wakes up.
    for (int attempt=0;hr==MF_E_INVALIDREQUEST && attempt<4;attempt++) {
        Sleep(1);
        hr=IMFSourceReader_SetCurrentPosition(v->reader,&GUID_NULL,&start);
    }
    return hr;
}

HRESULT wd_video_resume(WdVideo *v,int64_t position)
{
    if (!v || v->pending || v->frames || v->epoch || v->seek_target ||
        position<=0 || position>3600*WD_SECOND) return E_INVALIDARG;
    // Measure the time of the first displayed sample before seeking. For
    // some MP4 readers zero is two or more frame intervals into the stream.
    v->seek_target=position;
    return S_OK;
}

HRESULT wd_video_jump(WdVideo *v,int64_t position)
{
    if (!v || position<0 || position>3600*WD_SECOND) return E_INVALIDARG;
    v->recover_at=0; // A visibility change takes priority over late playback.
    if (v->pending) {
        // A ReadSample may already have completed while the desktop was
        // hidden. Drain that one callback before SetCurrentPosition. Do not
        // flush the decoder or wait on it from the controller thread.
        v->jump=position+1;
        return S_OK;
    }
    discard_lookahead(v);
    WD_RELEASE_COM(v->sample);
    v->jump=0;
    v->frames=v->blanks=0;
    v->last_time=v->epoch=v->seek_target=0;
    if (!v->calibrated) {
        v->seek_target=position;
        return S_OK;
    }
    HRESULT hr=seek(v,position);
    if (FAILED(hr)) {
        // Some readers can only rewind. Keep their usual loop behavior.
        if (!position || FAILED(seek(v,0))) return hr;
    } else {
        v->seek_target=position;
        v->seek_until=GetTickCount64()+2000;
    }
    return S_OK;
}

bool wd_video_catch_up(WdVideo *v,int64_t elapsed,int64_t duration)
{
    if (!v || !v->pending || !v->calibrated || v->jump || elapsed<=v->last_time ||
        duration<=0 || duration>3600*WD_SECOND) return false;
    // Keep absolute PTS across any number of loops. The queued ReadSample
    // must finish before the reader accepts SetCurrentPosition.
    v->recover_at=elapsed;
    v->recover_epoch=elapsed-elapsed%duration;
    return true;
}

static HRESULT rewind_video(WdVideo *v)
{
    discard_lookahead(v);
    WD_RELEASE_COM(v->sample);
    HRESULT hr=seek(v,0);
    if (FAILED(hr)) return hr;
    if (v->frames) {
        int64_t next=v->last_time+v->frame_time;
        // A clip's mean frame interval is not its final display interval.
        // Use the same visual boundary for full loops and partial plays.
        // Keep the decoded fallback for inconsistent metadata or a long
        // soundtrack. MKV readers often include a few extra audio packets.
        int64_t end=v->epoch+v->period;
        if (end>v->last_time && llabs(end-next)<=(v->matroska ? WD_MS_100NS : WD_SECOND/3)) {
            next=end;
        } else if (v->matroska) {
            int64_t rate=(WD_SECOND+v->frame_time/2)/v->frame_time;
            if (rate && llabs(WD_SECOND-rate*v->frame_time)<=rate) {
                int64_t exact=v->epoch+((int64_t)v->frames*WD_SECOND+rate/2)/rate;
                if (llabs(next-exact)<=WD_MS_100NS) next=exact;
            }
        }
        v->epoch=next;
    }
    v->seek_target=0;
    v->frames=0;
    return S_FALSE;
}

static bool current_format(WdVideo *v,IMFMediaType *type)
{
    GUID codec;
    UINT64 size;
    if (FAILED(IMFMediaType_GetGUID(type,&MF_MT_SUBTYPE,&codec)) ||
        !IsEqualGUID(&codec,&MFVideoFormat_NV12) ||
        FAILED(IMFMediaType_GetUINT64(type,&MF_MT_FRAME_SIZE,&size))) return false;
    UINT w=(UINT)(size>>32),h=(UINT)size;
    WdRect expected=v->visible,r=expected;
    return w>=v->width && w<=((v->width+127)&~127u) &&
           h>=v->height && h<=((v->height+127)&~127u) && !((w|h)&1) &&
           aperture(type,w,h,&r) && r.x==expected.x && r.y==expected.y && r.w==expected.w && r.h==expected.h;
}

HRESULT wd_video_take(WdVideo *v, int64_t *pts)
{
    if (!v->pending) return E_UNEXPECTED;
    v->pending=false;
    Callback *cb=v->callback;
    v->known_end=0;
    WD_RELEASE_COM(v->sample);
    v->sample=cb->sample;
    cb->sample=nullptr;
    if (FAILED(cb->result)) return cb->result;
    if (cb->flags & (MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED)) return WD_E_VIDEO;
    if (v->jump) {
        HRESULT hr=wd_video_jump(v,v->jump-1);
        return FAILED(hr) ? hr : S_FALSE;
    }
    if (cb->flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
        IMFMediaType *current=nullptr;
        bool valid=SUCCEEDED(IMFSourceReader_GetCurrentMediaType(
            v->reader,MF_SOURCE_READER_FIRST_VIDEO_STREAM,&current)) && current_format(v,current);
        WD_RELEASE_COM(current);
        if (!valid) return WD_E_VIDEO;
    }
    if (v->recover_at) {
        int64_t target=v->recover_at-v->recover_epoch;
        v->recover_at=0;
        if (SUCCEEDED(seek(v,target))) {
            discard_lookahead(v);
            WD_RELEASE_COM(v->sample);
            v->frames=v->blanks=0;
            v->last_time=v->epoch=v->recover_epoch;
            v->seek_target=target;
            v->seek_until=GetTickCount64()+2000;
            return S_FALSE;
        }
        // A non-seekable reader can still catch up in bounded bursts.
        // Consume its current callback without resetting the source clock.
    }
    bool eof=(cb->flags&MF_SOURCE_READERF_ENDOFSTREAM)!=0;
    if (v->sample && (cb->pts < -WD_SECOND || cb->pts > 3601*WD_SECOND)) return WD_E_VIDEO;
    if (v->candidate && (eof || (v->sample && cb->pts-v->first_time>v->seek_target+1000))) {
        // Some readers stamp every sample with the nominal duration, even
        // when a variable-rate picture is held for several frame intervals.
        // The next actual timestamp determines the end of the held frame.
        *pts=v->epoch+v->candidate_time;
        v->known_end=v->epoch+(eof ? v->period : cb->pts-v->first_time);
        if (v->known_end<=*pts || v->known_end-*pts>2*WD_SECOND) return WD_E_VIDEO;
        cb->sample=v->sample;
        v->buffered=true;
        v->sample=v->candidate;
        v->candidate=nullptr;
        v->last_time=*pts;
        v->seek_target=0;
        v->frames=1;
        return S_OK;
    }
    if (eof)
        return v->frames || v->seek_target ? rewind_video(v) : WD_E_VIDEO;
    if (!v->sample) return ++v->blanks<16 ? S_FALSE : WD_E_VIDEO;
    v->blanks=0;
    if (!v->frames) {
        // The Windows Matroska source can report half the encoded rate.
        // Use the first sample's declared duration for the seam and the
        // library. During playback the original timestamps remain authoritative.
        if (v->matroska && !v->calibrated) {
            LONGLONG duration;
            if (SUCCEEDED(IMFSample_GetSampleDuration(v->sample,&duration)) && duration>0) {
                if (duration>WD_SECOND || duration*60500<WD_SECOND*1000) return WD_E_VIDEO;
                v->frame_time=duration;
            }
        }
        if (!v->calibrated) {
            v->first_time=cb->pts;
            v->calibrated=true;
            if (v->seek_target) {
                v->seek_until=GetTickCount64()+2000;
                if (v->seek_target>=v->frame_time*3) {
                    if (SUCCEEDED(seek(v,v->seek_target))) {
                        WD_RELEASE_COM(v->sample);
                        return S_FALSE;
                    }
                    v->seek_target=0;
                }
            }
        }
        if (v->seek_target) {
            // Hold at most one preceding picture while seeking. An exact
            // match (within 0.1 ms of timestamp conversion) needs no read
            // ahead. Ordinary playback still requests one sample at a time.
            int64_t position=cb->pts-v->first_time;
            if (v->candidate && position<=v->candidate_time) return WD_E_VIDEO;
            WD_RELEASE_COM(v->candidate);
            if (position<v->seek_target-1000) {
                if (GetTickCount64()>=v->seek_until) return rewind_video(v);
                v->candidate=v->sample;
                v->candidate_time=position;
                v->sample=nullptr;
                return S_FALSE;
            }
            v->seek_target=0;
        } else v->first_time=cb->pts;
    }
    *pts=v->epoch+(cb->pts-v->first_time);
    if (v->frames && (*pts<=v->last_time || *pts-v->last_time > 2*WD_SECOND)) return WD_E_VIDEO;
    v->last_time=*pts;
    v->frames++;
    return S_OK;
}

HRESULT wd_video_draw(WdVideo *v)
{
    return wd_video_present(v,1);
}

HRESULT wd_video_present(WdVideo *v,unsigned mask)
{
    HRESULT hr;
    IMFMediaBuffer *buffer=nullptr;
    IMFDXGIBuffer *dxgi=nullptr;
    ID3D11Texture2D *texture=nullptr;
    ID3D11VideoProcessorInputView *input=nullptr;
    UINT sub;
    WD_REQUIRE(v && v->sample && mask && mask<(1u<<WD_MAX_OUTPUTS),E_UNEXPECTED);
    if (v->cost) *v->cost=(WdSubmitTime){};
    WD_TRY(IMFSample_GetBufferByIndex(v->sample,0,&buffer));
    WD_REQUIRE(SUCCEEDED(IMFMediaBuffer_QueryInterface(buffer,&IID_IMFDXGIBuffer,(void **)&dxgi)),WD_E_DECODER);
    WD_TRY(IMFDXGIBuffer_GetResource(dxgi,&IID_ID3D11Texture2D,(void **)&texture));
    WD_TRY(IMFDXGIBuffer_GetSubresourceIndex(dxgi,&sub));
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D_GetDesc(texture,&desc);
    // Reject software samples, converted RGB frames and ordinary upload textures.
    WD_REQUIRE(desc.Format==DXGI_FORMAT_NV12 && desc.BindFlags&D3D11_BIND_DECODER &&
               desc.Width>=v->width && desc.Height>=v->height && sub<desc.ArraySize,WD_E_DECODER);
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC view={
        .ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D, .Texture2D={.ArraySlice=sub}};
    // Each active panel uses its own crop, scale and presentation surface.
    // The sample, texture, media clock and decoder are shared by the group.
    for (unsigned i=0;mask;i++,mask>>=1) {
        if (!(mask&1)) continue;
        VideoPanel *screen=&v->panels[i];
        if (screen->background) {
            ID3D11DeviceContext_ClearRenderTargetView(v->context,screen->background,screen->color);
        } else {
            WD_REQUIRE(screen->view,E_UNEXPECTED);
            WD_TRY(ID3D11VideoDevice_CreateVideoProcessorInputView(v->video,(ID3D11Resource *)texture,
                                                                  screen->formats,&view,&input));
            D3D11_VIDEO_PROCESSOR_STREAM stream={.Enable=TRUE,.pInputSurface=input};
            int64_t before=v->cost ? wd_clock() : 0;
            WD_TRY(ID3D11VideoContext_VideoProcessorBlt(v->pipeline,screen->processor,screen->view,0,1,&stream));
            if (v->cost) v->cost->blit+=wd_clock()-before;
            WD_RELEASE_COM(input);
            input=nullptr;
        }
        if (screen->swap) {
#ifdef WD_CLOCK_TEST
            if (v->cost) wd_clock_capture(v,i);
#endif
            int64_t before=v->cost ? wd_clock() : 0;
            WD_TRY(IDXGISwapChain_Present(screen->swap,0,0));
            if (v->cost) v->cost->swap+=wd_clock()-before;
        }
    }
    hr=S_OK;
cleanup:
    WD_RELEASE_COM(input);
    WD_RELEASE_COM(texture);
    WD_RELEASE_COM(dxgi);
    WD_RELEASE_COM(buffer);
    return hr;
}

// This path is only used to create a library poster or a diagnostic capture.
HRESULT wd_video_snapshot(WdVideo *v, WdImage *image)
{
    return wd_video_capture(v,0,image);
}

HRESULT wd_video_capture(WdVideo *v,unsigned index,WdImage *image)
{
    if (!v || index>=WD_MAX_OUTPUTS || !v->panels[index].target || !image) return E_INVALIDARG;
    VideoPanel *screen=&v->panels[index];
    HRESULT hr;
    ID3D11Texture2D *copy=nullptr;
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D_GetDesc(screen->target,&desc);
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    desc.MiscFlags=0;
    WD_TRY(ID3D11Device_CreateTexture2D(v->device,&desc,nullptr,&copy));
    ID3D11DeviceContext_CopyResource(v->context,(ID3D11Resource *)copy,(ID3D11Resource *)screen->target);
    WD_REQUIRE(wd_image_new(image,desc.Width,desc.Height,0),E_OUTOFMEMORY);
    D3D11_MAPPED_SUBRESOURCE map;
    WD_TRY(ID3D11DeviceContext_Map(v->context,(ID3D11Resource *)copy,0,D3D11_MAP_READ,0,&map));
    for (UINT y=0;y<desc.Height;y++)
        memcpy(image->pixels+y*desc.Width,(BYTE *)map.pData+y*map.RowPitch,desc.Width*4);
    ID3D11DeviceContext_Unmap(v->context,(ID3D11Resource *)copy,0);
cleanup:
    if (FAILED(hr)) wd_image_free(image);
    WD_RELEASE_COM(copy);
    return hr;
}

HRESULT wd_video_thumbnail(HANDLE file, WdSource *source, WdImage *image)
{
    WdVideo *v=nullptr;
    HRESULT hr;
    WD_TRY(wd_video_open(&v,file,source));
    WdRect size=wd_fit(source->width,source->height,WD_THUMB_W,WD_THUMB_H,WD_CONTAIN).target;
    WD_TRY(wd_video_target(v,nullptr,size.w,size.h,WD_STRETCH,0));
    int64_t pts;
    do {
        WD_TRY(wd_video_request(v));
        WD_REQUIRE(WaitForSingleObject(wd_video_event(v),5000)==WAIT_OBJECT_0,WD_E_TIMEOUT);
        WD_TRY(wd_video_take(v,&pts));
    } while (hr==S_FALSE);
    if (v->matroska) source->fps1000=(int)((WD_SECOND*1000+v->frame_time/2)/v->frame_time);
    WD_TRY(wd_video_draw(v));
    WD_TRY(wd_video_snapshot(v,image));
cleanup:
    wd_video_close(v);
    return hr;
}
