#include "gpu.h"
#include "com.h"

// DXVA_ModeAV1_VLD_Profile0 from dxva.h. Older dxguid import libraries
// declare the profile in the headers but do not export a GUID for it.
static const GUID av1={0xb8be4ccb,0xcf53,0x46ba,{0x8d,0x59,0xd6,0xb8,0xa6,0xda,0x5d,0x2a}};

static bool decoder(ID3D11VideoDevice *video,WdDecode need,WdGpuInfo *info)
{
    static const GUID *const profiles[WD_CODEC_COUNT]={
        [WD_H264]=&D3D11_DECODER_PROFILE_H264_VLD_NOFGT,
        [WD_HEVC]=&D3D11_DECODER_PROFILE_HEVC_VLD_MAIN,
        [WD_VP9]=&D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0,
        [WD_AV1]=&av1
    };
    WdCodec codec=need.codec;
    if ((unsigned)codec>=WD_CODEC_COUNT || !profiles[codec]) return false;
    D3D11_VIDEO_DECODER_DESC desc={*profiles[codec],need.width,need.height,DXGI_FORMAT_NV12};
    BOOL nv12=FALSE;
    UINT configs=0;
    info->nv12[codec]=SUCCEEDED(ID3D11VideoDevice_CheckVideoDecoderFormat(
        video,&desc.Guid,desc.OutputFormat,&nv12)) && nv12;
    info->configs[codec]=info->nv12[codec] &&
        SUCCEEDED(ID3D11VideoDevice_GetVideoDecoderConfigCount(video,&desc,&configs)) ? configs : 0;
    return info->configs[codec]!=0;
}

// Decode by itself cannot guarantee presentation without a CPU color conversion.
static bool processor(ID3D11VideoDevice *video,UINT w,UINT h)
{
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC contents={
        .InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE,.InputFrameRate={30,1},
        .InputWidth=w,.InputHeight=h,.OutputFrameRate={30,1},.OutputWidth=w,.OutputHeight=h,
        .Usage=D3D11_VIDEO_USAGE_OPTIMAL_SPEED
    };
    ID3D11VideoProcessorEnumerator *formats=nullptr;
    if (FAILED(ID3D11VideoDevice_CreateVideoProcessorEnumerator(video,&contents,&formats))) return false;
    UINT input=0,output=0;
    bool supported=SUCCEEDED(ID3D11VideoProcessorEnumerator_CheckVideoProcessorFormat(
        formats,DXGI_FORMAT_NV12,&input)) && (input&D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) &&
        SUCCEEDED(ID3D11VideoProcessorEnumerator_CheckVideoProcessorFormat(
        formats,DXGI_FORMAT_B8G8R8A8_UNORM,&output)) && (output&D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT);
    WD_RELEASE_COM(formats);
    return supported;
}

bool wd_gpu_support(ID3D11VideoDevice *video,WdDecode need,WdGpuInfo *info)
{
    info->codec=need.codec;
    info->processor=decoder(video,need,info) && processor(video,need.width,need.height);
    return info->processor;
}

void wd_gpu_close(WdGpu *gpu)
{
    WD_RELEASE_COM(gpu->pipeline);
    WD_RELEASE_COM(gpu->video);
    WD_RELEASE_COM(gpu->context);
    WD_RELEASE_COM(gpu->device);
}

static bool describe(IDXGIAdapter1 *adapter,HMONITOR monitor,WdGpuInfo *info)
{
    DXGI_ADAPTER_DESC1 desc;
    if (FAILED(IDXGIAdapter1_GetDesc1(adapter,&desc)) ||
        (desc.Flags&(DXGI_ADAPTER_FLAG_SOFTWARE|DXGI_ADAPTER_FLAG_REMOTE))) return false;
    *info=(WdGpuInfo){.vendor=desc.VendorId,.device=desc.DeviceId};
    wd_copy(info->name,WD_LEN(info->name),desc.Description);
    IDXGIOutput *out=nullptr;
    for (UINT n=0;SUCCEEDED(IDXGIAdapter1_EnumOutputs(adapter,n,&out));n++) {
        DXGI_OUTPUT_DESC d;
        if (SUCCEEDED(IDXGIOutput_GetDesc(out,&d)) && d.AttachedToDesktop) {
            info->outputs++;
            if (monitor && d.Monitor==monitor) info->attached=true;
        }
        WD_RELEASE_COM(out);
    }
    return true;
}

static HRESULT create(WdGpu *gpu,IDXGIAdapter1 *adapter,WdDecode need)
{
    HRESULT hr;
    ID3D11Multithread *multi=nullptr;
    const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
    UINT flags=D3D11_CREATE_DEVICE_VIDEO_SUPPORT|D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    WD_TRY(D3D11CreateDevice((IDXGIAdapter *)adapter,D3D_DRIVER_TYPE_UNKNOWN,nullptr,flags,levels,
                             WD_LEN(levels),D3D11_SDK_VERSION,&gpu->device,nullptr,&gpu->context));
    WD_TRY(ID3D11Device_QueryInterface(gpu->device,&IID_ID3D11Multithread,(void **)&multi));
    ID3D11Multithread_SetMultithreadProtected(multi,TRUE);
    WD_TRY(ID3D11Device_QueryInterface(gpu->device,&IID_ID3D11VideoDevice,(void **)&gpu->video));
    WD_TRY(ID3D11DeviceContext_QueryInterface(gpu->context,&IID_ID3D11VideoContext,(void **)&gpu->pipeline));
    // The first reader discovers the actual stream type. A retry already
    // knows the type, and must skip adapters without this specific profile.
    if (need.codec) WD_REQUIRE(wd_gpu_support(gpu->video,need,&gpu->info),WD_E_DECODER);
cleanup:
    WD_RELEASE_COM(multi);
    if (FAILED(hr)) wd_gpu_close(gpu);
    return hr;
}

HRESULT wd_gpu_create(WdGpu *gpu,WdGpuMode mode,HMONITOR monitor,WdDecode need)
{
    *gpu=(WdGpu){};
    IDXGIFactory6 *factory=nullptr;
    HRESULT hr=CreateDXGIFactory1(&IID_IDXGIFactory6,(void **)&factory);
    if (FAILED(hr)) return WD_E_DECODER;
    DXGI_GPU_PREFERENCE pref=mode==WD_GPU_SPEED ? DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE :
                             DXGI_GPU_PREFERENCE_MINIMUM_POWER;
    // In display mode only try the other devices if the output owner is unusable.
    // Avoid creating a context on a sleeping discrete GPU merely to sort devices.
    int first=mode==WD_GPU_DISPLAY && monitor ? 0 : 1;
    for (int pass=first;pass<2;pass++) {
        IDXGIAdapter1 *adapter=nullptr;
        for (UINT i=0;SUCCEEDED(IDXGIFactory6_EnumAdapterByGpuPreference(factory,i,pref,
                                         &IID_IDXGIAdapter1,(void **)&adapter));i++) {
            if (describe(adapter,monitor,&gpu->info) && (first || gpu->info.attached==(pass==0)) &&
                SUCCEEDED(create(gpu,adapter,need))) {
                WD_RELEASE_COM(adapter);
                WD_RELEASE_COM(factory);
                return S_OK;
            }
            WD_RELEASE_COM(adapter);
        }
    }
    WD_RELEASE_COM(factory);
    return WD_E_DECODER;
}

int wd_gpu_inspect(WdGpuInfo *info,int capacity,UINT width,UINT height)
{
    IDXGIFactory6 *factory=nullptr;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory6,(void **)&factory))) return 0;
    IDXGIAdapter1 *adapter=nullptr;
    int count=0;
    for (UINT i=0;count<capacity && SUCCEEDED(IDXGIFactory6_EnumAdapterByGpuPreference(factory,i,
             DXGI_GPU_PREFERENCE_MINIMUM_POWER,&IID_IDXGIAdapter1,(void **)&adapter));i++) {
        WdGpu gpu={};
        if (describe(adapter,nullptr,&gpu.info)) {
            if (SUCCEEDED(create(&gpu,adapter,(WdDecode){}))) {
                gpu.info.processor=processor(gpu.video,width,height);
                for (WdCodec c=WD_H264;c<WD_CODEC_COUNT;c++)
                    decoder(gpu.video,(WdDecode){c,width,height},&gpu.info);
            }
            info[count++]=gpu.info;
            wd_gpu_close(&gpu);
        }
        WD_RELEASE_COM(adapter);
    }
    WD_RELEASE_COM(factory);
    return count;
}
