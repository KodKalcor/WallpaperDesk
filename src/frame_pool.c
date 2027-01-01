#include "frame_pool.h"
#include <mfapi.h>
#include <limits.h>
#include <stdlib.h>

// Each outstanding IMFMediaBuffer keeps its pool alive, even if an
// asynchronous encoder releases it after Finalize or cancellation.
enum { INITIAL=2, CAPACITY=4 };
typedef struct {
    IMFMediaBuffer iface;
    LONG refs,length;
    WdFramePool *pool;
    BYTE *data;
} VideoBuffer;
struct WdFramePool {
    LONG refs;
    SRWLOCK lock;
    CONDITION_VARIABLE changed;
    DWORD size;
    bool overflow;
    unsigned count,idle;
    VideoBuffer slots[CAPACITY];
};

void wd_frame_pool_release(WdFramePool *pool)
{
    if (pool && !InterlockedDecrement(&pool->refs)) {
        for (int i=0;i<CAPACITY;i++)
            if (pool->slots[i].data) VirtualFree(pool->slots[i].data,0,MEM_RELEASE);
        free(pool);
    }
}

static ULONG STDMETHODCALLTYPE retain_buffer(IMFMediaBuffer *self)
{
    return InterlockedIncrement(&((VideoBuffer *)self)->refs);
}

static ULONG STDMETHODCALLTYPE release_buffer(IMFMediaBuffer *self)
{
    VideoBuffer *frame=(VideoBuffer *)self;
    LONG refs=InterlockedDecrement(&frame->refs);
    if (!refs) {
        WdFramePool *pool=frame->pool;
        AcquireSRWLockExclusive(&pool->lock);
        pool->idle|=1u<<(frame-pool->slots);
        if (pool->idle==(1u<<pool->count)-1) pool->overflow=false;
        WakeConditionVariable(&pool->changed);
        ReleaseSRWLockExclusive(&pool->lock);
        wd_frame_pool_release(pool);
    }
    return refs;
}

static HRESULT STDMETHODCALLTYPE query_buffer(IMFMediaBuffer *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=nullptr;
    if (!iid) return E_POINTER;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IMFMediaBuffer)) return E_NOINTERFACE;
    retain_buffer(self);
    *out=self;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE lock_buffer(IMFMediaBuffer *self,BYTE **data,DWORD *max,DWORD *used)
{
    if (!data) return E_POINTER;
    VideoBuffer *frame=(VideoBuffer *)self;
    *data=frame->data;
    if (max) *max=frame->pool->size;
    if (used) *used=InterlockedCompareExchange(&frame->length,0,0);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE unlock_buffer(IMFMediaBuffer *self)
{
    (void)self;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE used_bytes(IMFMediaBuffer *self,DWORD *out)
{
    if (!out) return E_POINTER;
    *out=InterlockedCompareExchange(&((VideoBuffer *)self)->length,0,0);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE set_bytes(IMFMediaBuffer *self,DWORD value)
{
    VideoBuffer *frame=(VideoBuffer *)self;
    if (value>frame->pool->size) return E_INVALIDARG;
    InterlockedExchange(&frame->length,(LONG)value);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE max_bytes(IMFMediaBuffer *self,DWORD *out)
{
    if (!out) return E_POINTER;
    *out=((VideoBuffer *)self)->pool->size;
    return S_OK;
}

static IMFMediaBufferVtbl buffer_methods={query_buffer,retain_buffer,release_buffer,lock_buffer,
                                         unlock_buffer,used_bytes,set_bytes,max_bytes};

HRESULT wd_frame_buffer(WdFramePool **slot,DWORD bytes,IMFMediaBuffer **out)
{
    if (!out) return E_POINTER;
    *out=nullptr;
    if (!slot) return E_POINTER;
    if (!bytes || bytes>LONG_MAX) return E_INVALIDARG;
    if (!*slot) {
        WdFramePool *pool=calloc(1,sizeof(*pool));
        if (!pool) return E_OUTOFMEMORY;
        InitializeSRWLock(&pool->lock);
        InitializeConditionVariable(&pool->changed);
        pool->refs=1;
        pool->size=bytes;
        pool->count=INITIAL;
        pool->idle=(1u<<INITIAL)-1;
        *slot=pool;
    }
    WdFramePool *pool=*slot;
    if (pool->size!=bytes) return E_INVALIDARG;

    // A transform may keep several frames until it gets more input. Allow
    // extra slots after a bounded wait, then use MF buffers until the queue
    // drains. Never wait indefinitely for an encoder needing another frame.
    AcquireSRWLockExclusive(&pool->lock);
    if (!pool->idle && !pool->overflow) {
        SleepConditionVariableSRW(&pool->changed,&pool->lock,100,0);
        if (!pool->idle && pool->count<CAPACITY)
            pool->idle=1u<<pool->count++;
    }
    if (!pool->idle) {
        pool->overflow=true;
        ReleaseSRWLockExclusive(&pool->lock);
        return MFCreateMemoryBuffer(bytes,out);
    }
    unsigned i=0;
    while (!(pool->idle&(1u<<i))) ++i;
    pool->idle&=~(1u<<i);
    ReleaseSRWLockExclusive(&pool->lock);

    VideoBuffer *frame=&pool->slots[i];
    frame->refs=1;
    frame->length=0;
    InterlockedIncrement(&pool->refs);
    if (!frame->data) {
        frame->pool=pool;
        frame->iface.lpVtbl=&buffer_methods;
        frame->data=VirtualAlloc(nullptr,bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        if (!frame->data) {
            release_buffer(&frame->iface);
            return E_OUTOFMEMORY;
        }
    }
    *out=&frame->iface;
    return S_OK;
}
