#pragma once
#include "store.h"
#include "upscale.h"

enum { WD_ENCODE_ABI=0x57445301 };
typedef struct {
    unsigned abi;
    WdSource source;
    WCHAR temporary[WD_PATH];
    WdScaleTarget target;
    WdDetail detail;
    unsigned width,height,bitrate;
    volatile LONG cancel,progress,frames,created;
    bool audio,passthrough;
    HRESULT result;
} WdEncode;

// The caller owns this record until the worker returns. Only designated
// interlocked values may be observed while it runs.
typedef struct {
    int64_t source,output;
    WdScaleTarget target;
    WdDetail detail;
    WCHAR destination[WD_PATH]; // empty chooses a reusable library copy
    volatile LONG cancel,progress,frames;
    int width,height;
    bool cached;
    HRESULT result;
} WdScaleWork;

HRESULT wd_scale_run(WdScaleWork *work,WdStore *db);
int wd_encode_worker(const WCHAR *argument);
unsigned wd_scale_bitrate(int w,int h,int fps1000);
