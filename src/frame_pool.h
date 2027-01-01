#pragma once
#include "win.h"
#include <mfobjects.h>

// One export thread borrows NV12 buffers. Media Foundation may retain
// and release any buffer on another thread, even after the export ends.
typedef struct WdFramePool WdFramePool;
HRESULT wd_frame_buffer(WdFramePool **pool,DWORD bytes,IMFMediaBuffer **out);
void wd_frame_pool_release(WdFramePool *pool);
