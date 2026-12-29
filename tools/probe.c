#if !defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L
#error ISO C23 required
#endif

#include <windows.h>
#include <objbase.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfobjects.h>
#include <stdio.h>

static_assert(sizeof(void *) == 8, "64-bit target required");

int wmain(void)
{
    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0
    };
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ID3D11Device *device = nullptr;
    ID3D11VideoDevice *video = nullptr;
    IMFDXGIDeviceManager *manager = nullptr;
    void *iface = nullptr;
    D3D11_VIDEO_DECODER_DESC desc = {};
    UINT token = 0, count = 0;
    BOOL nv12 = FALSE;
    bool com_ready = false, mf_ready = false;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) goto cleanup;
    com_ready = true;

    hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) goto cleanup;
    mf_ready = true;

    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        levels, 2, D3D11_SDK_VERSION, &device, &level, nullptr);
    if (FAILED(hr)) goto cleanup;

    hr = MFCreateDXGIDeviceManager(&token, &manager);
    if (FAILED(hr)) goto cleanup;
    hr = IMFDXGIDeviceManager_ResetDevice(manager, (IUnknown *)device, token);
    if (FAILED(hr)) goto cleanup;
    hr = ID3D11Device_QueryInterface(device, &IID_ID3D11VideoDevice, &iface);
    if (FAILED(hr)) goto cleanup;
    video = iface;

    desc.Guid = D3D11_DECODER_PROFILE_H264_VLD_NOFGT;
    desc.SampleWidth = 1920;
    desc.SampleHeight = 1080;
    desc.OutputFormat = DXGI_FORMAT_NV12;
    hr = ID3D11VideoDevice_CheckVideoDecoderFormat(
        video, &desc.Guid, desc.OutputFormat, &nv12);
    if (FAILED(hr) || !nv12) goto cleanup;
    hr = ID3D11VideoDevice_GetVideoDecoderConfigCount(video, &desc, &count);

cleanup:
    if (video) ID3D11VideoDevice_Release(video);
    if (manager) IMFDXGIDeviceManager_Release(manager);
    if (device) ID3D11Device_Release(device);
    if (mf_ready) {
        HRESULT shutdown_hr = MFShutdown();
        if (SUCCEEDED(hr)) hr = shutdown_hr;
    }
    if (com_ready) CoUninitialize();

    if (FAILED(hr)) {
        fprintf(stderr, "HRESULT=0x%08lX\n", (unsigned long)hr);
        return 1;
    }
    printf("C=%ld D3D=0x%X H264_NV12_1080p_configs=%u\n",
        (long)__STDC_VERSION__, (unsigned)level, count);
    return count ? 0 : 2;
}
