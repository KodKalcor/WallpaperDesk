#pragma once
#include "win.h"
#include <d3d11_4.h>
#include <dxgi1_6.h>

typedef struct {
    WdCodec codec;
    UINT width,height;
} WdDecode;

typedef struct {
    unsigned vendor, device, outputs, configs[WD_CODEC_COUNT];
    bool attached, nv12[WD_CODEC_COUNT], processor;
    WdCodec codec;
    WCHAR name[128];
} WdGpuInfo;

typedef struct {
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    ID3D11VideoDevice *video;
    ID3D11VideoContext *pipeline;
    WdGpuInfo info;
} WdGpu;

HRESULT wd_gpu_create(WdGpu *gpu,WdGpuMode mode,HMONITOR monitor,WdDecode need);
int wd_gpu_inspect(WdGpuInfo *info,int capacity,UINT width,UINT height);
void wd_gpu_close(WdGpu *gpu);
bool wd_gpu_support(ID3D11VideoDevice *video,WdDecode need,WdGpuInfo *info);
