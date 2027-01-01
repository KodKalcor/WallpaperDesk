#pragma once
#include "store.h"
#include "upscale.h"
#include "compare.h"

enum { WD_ENCODE_ABI=0x57445302, WD_SCALE_NAME=218 };
#define WD_SCALE_MAX_BYTES (4096ull*1024*1024)
#define WD_SCALE_MAX_TIME (3600*WD_SECOND)
typedef struct {
    unsigned abi;
    WdSource source;
    WCHAR temporary[WD_PATH];
    WdScaleTarget target;
    WdDetail detail;
    unsigned width,height,bitrate;
    unsigned sample,sample_ms;
    volatile LONG cancel,progress,frames,created;
    bool audio,passthrough;
    HRESULT result;
} WdEncode;

// This larger shared mapping exists only while sampling a frame.
typedef struct {
    WdEncode request;
    WdComparison pair;
} WdFrameRequest;

// The caller owns this record until the worker returns. Only designated
// interlocked values may be observed while it runs.
typedef struct {
    int64_t source,output;
    WdScaleTarget target;
    WdDetail detail;
    WCHAR destination[WD_PATH]; // empty chooses a reusable library copy
    // Both fields are required for an in-memory sample (1..99 percent).
    // For ordinary exports both are zero. The caller owns the comparison.
    unsigned sample,sample_ms;
    WdComparison *pair;
    volatile LONG cancel,progress,frames;
    int width,height;
    bool cached;
    HRESULT result;
} WdScaleWork;

HRESULT wd_scale_run(WdScaleWork *work,WdStore *db);
void wd_scale_filename(WCHAR name[static WD_SCALE_NAME],const WCHAR *path,int width,int height,WdDetail detail);
int wd_encode_worker(const WCHAR *argument);
unsigned wd_scale_bitrate(int w,int h,int fps1000);
uint64_t wd_scale_reserve(unsigned bitrate,int64_t duration);
