#pragma once
#include "win.h"
#include <d3d11_4.h>
#include <dxgi1_6.h>

typedef struct {
    unsigned vendor, device, outputs, configs;
    bool attached, nv12, processor;
    WCHAR name[128];
} WdGpuInfo;

typedef struct {
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    ID3D11VideoDevice *video;
    ID3D11VideoContext *pipeline;
    WdGpuInfo info;
} WdGpu;

HRESULT wd_gpu_create(WdGpu *gpu,WdGpuMode mode,HMONITOR monitor,UINT w,UINT h);
int wd_gpu_inspect(WdGpuInfo *info,int capacity,UINT width,UINT height);
void wd_gpu_close(WdGpu *gpu);
bool wd_gpu_support(ID3D11VideoDevice *video,UINT w,UINT h,WdGpuInfo *info);
