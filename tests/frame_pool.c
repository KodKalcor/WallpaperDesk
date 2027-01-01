#include "frame_pool.h"
#include <mfapi.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"pool:%d %s\n",__LINE__,#x); return 1; } } while (0)
enum { FRAME=640*360*3/2, ROUNDS=4096 };

static int samples(void)
{
    WdFramePool *pool=nullptr;
    IMFMediaBuffer *a=nullptr,*b=nullptr,*c=nullptr;
    CHECK(wd_frame_buffer(&pool,FRAME,nullptr)==E_POINTER && !pool);
    CHECK(wd_frame_buffer(nullptr,FRAME,&a)==E_POINTER && !a);
    CHECK(wd_frame_buffer(&pool,0,&a)==E_INVALIDARG && !a && !pool);
    CHECK(wd_frame_buffer(&pool,MAXDWORD,&a)==E_INVALIDARG && !a && !pool);
    CHECK(wd_frame_buffer(&pool,FRAME,&a)==S_OK && a);
    CHECK(wd_frame_buffer(&pool,FRAME/2,&b)==E_INVALIDARG && !b);
    CHECK(IMFMediaBuffer_GetMaxLength(a,nullptr)==E_POINTER);
    CHECK(IMFMediaBuffer_GetCurrentLength(a,nullptr)==E_POINTER);
    CHECK(IMFMediaBuffer_Lock(a,nullptr,nullptr,nullptr)==E_POINTER);
    DWORD used=1,bytes=0;
    BYTE *data=nullptr;
    CHECK(IMFMediaBuffer_Lock(a,&data,&bytes,&used)==S_OK && data && bytes==FRAME && !used);
    CHECK((uintptr_t)data%64==0);
    memset(data,0x63,FRAME);
    CHECK(IMFMediaBuffer_Unlock(a)==S_OK && IMFMediaBuffer_SetCurrentLength(a,FRAME)==S_OK);
    CHECK(IMFMediaBuffer_SetCurrentLength(a,FRAME+1)==E_INVALIDARG);
    CHECK(IMFMediaBuffer_GetCurrentLength(a,&used)==S_OK && used==FRAME);
    CHECK(IMFMediaBuffer_GetMaxLength(a,&bytes)==S_OK && bytes==FRAME);
    void *other=a;
    CHECK(IMFMediaBuffer_QueryInterface(a,&IID_IMFMediaBuffer,nullptr)==E_POINTER);
    CHECK(IMFMediaBuffer_QueryInterface(a,&IID_IMFSample,&other)==E_NOINTERFACE && !other);
    CHECK(IMFMediaBuffer_QueryInterface(a,&IID_IUnknown,&other)==S_OK && other==a);
    IUnknown *identity=other;
    CHECK(IUnknown_QueryInterface(identity,&IID_IMFMediaBuffer,&other)==S_OK && other==a);
    IUnknown_Release(identity);
    IMFMediaBuffer_Release(a);

    IMFSample *sample=nullptr;
    CHECK(MFCreateSample(&sample)==S_OK && IMFSample_AddBuffer(sample,a)==S_OK);
    IMFMediaBuffer_Release(a);
    CHECK(wd_frame_buffer(&pool,FRAME,&b)==S_OK && b!=a);
    CHECK(IMFMediaBuffer_SetCurrentLength(b,72)==S_OK);
    CHECK(IMFSample_GetBufferByIndex(sample,0,&c)==S_OK && c==a);
    IMFSample_Release(sample);
    CHECK(IMFMediaBuffer_Lock(c,&data,nullptr,&used)==S_OK && used==FRAME);
    CHECK(data[0]==0x63 && data[FRAME-1]==0x63);
    CHECK(IMFMediaBuffer_Unlock(c)==S_OK);
    IMFMediaBuffer_Release(c);
    CHECK(wd_frame_buffer(&pool,FRAME,&c)==S_OK && c==a);
    CHECK(IMFMediaBuffer_GetCurrentLength(c,&used)==S_OK && used==0);

    // Cancellation drops the writer's pool reference before the transform
    // releases its final input. Both outstanding buffers must remain valid.
    wd_frame_pool_release(pool);
    CHECK(IMFMediaBuffer_GetCurrentLength(b,&used)==S_OK && used==72);
    IMFMediaBuffer_Release(b);
    CHECK(IMFMediaBuffer_Lock(c,&data,&bytes,nullptr)==S_OK && bytes==FRAME);
    data[FRAME-1]=0x27;
    CHECK(IMFMediaBuffer_Unlock(c)==S_OK && !IMFMediaBuffer_Release(c));
    return 0;
}

static int lookahead(void)
{
    WdFramePool *pool=nullptr;
    IMFMediaBuffer *held[8]={};
    for (unsigned i=0;i<WD_LEN(held);i++) {
        CHECK(wd_frame_buffer(&pool,FRAME,&held[i])==S_OK);
        for (unsigned k=0;k<i;k++) CHECK(held[i]!=held[k]);
        CHECK(IMFMediaBuffer_SetCurrentLength(held[i],i+1)==S_OK);
    }
    // More live frames than the cache can hold. Fall back to independent
    // MF buffers, then reuse the original cache when the backlog clears.
    for (unsigned i=0;i<WD_LEN(held);i++) {
        DWORD used=0;
        CHECK(IMFMediaBuffer_GetCurrentLength(held[i],&used)==S_OK && used==i+1);
        IMFMediaBuffer_Release(held[i]);
    }
    IMFMediaBuffer *reused=nullptr;
    CHECK(wd_frame_buffer(&pool,FRAME,&reused)==S_OK && reused==held[0]);
    IMFMediaBuffer_Release(reused);
    wd_frame_pool_release(pool);
    return 0;
}

typedef struct {
    HANDLE offer,received;
    IMFMediaBuffer *frame;
} Consumer;

static DWORD WINAPI consume(void *context)
{
    Consumer *c=context;
    for (unsigned i=0;i<ROUNDS;i++) {
        if (WaitForSingleObject(c->offer,5000)!=WAIT_OBJECT_0) return 1;
        IMFMediaBuffer *frame=c->frame;
        SetEvent(c->received);
        // Keep a reference while the producer requests its next buffer.
        if (i%64==0) Sleep(1);
        DWORD used;
        BYTE *data;
        if (IMFMediaBuffer_Lock(frame,&data,nullptr,&used)!=S_OK ||
            used!=FRAME || data[0]!=(BYTE)i || data[FRAME-1]!=(BYTE)~i ||
            IMFMediaBuffer_Unlock(frame)!=S_OK) return 2;
        IMFMediaBuffer_Release(frame);
    }
    return 0;
}

static int threaded(void)
{
    WdFramePool *pool=nullptr;
    IMFMediaBuffer *held=nullptr;
    CHECK(wd_frame_buffer(&pool,FRAME,&held)==S_OK);
    static Consumer c;
    c.offer=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    c.received=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    CHECK(c.offer && c.received);
    HANDLE reader=CreateThread(nullptr,0,consume,&c,0,nullptr);
    CHECK(reader);
    HANDLE events[]={c.received,reader};
    for (unsigned i=0;i<ROUNDS;i++) {
        IMFMediaBuffer *frame;
        CHECK(wd_frame_buffer(&pool,FRAME,&frame)==S_OK);
        DWORD used=1;
        BYTE *data;
        CHECK(IMFMediaBuffer_Lock(frame,&data,nullptr,&used)==S_OK && !used);
        data[0]=(BYTE)i;
        data[FRAME-1]=(BYTE)~i;
        CHECK(IMFMediaBuffer_Unlock(frame)==S_OK && IMFMediaBuffer_SetCurrentLength(frame,FRAME)==S_OK);
        c.frame=frame;
        CHECK(SetEvent(c.offer));
        CHECK(WaitForMultipleObjects(WD_LEN(events),events,FALSE,5000)==WAIT_OBJECT_0);
    }
    IMFMediaBuffer_Release(held);
    wd_frame_pool_release(pool);
    CHECK(WaitForSingleObject(reader,5000)==WAIT_OBJECT_0);
    DWORD code;
    CHECK(GetExitCodeThread(reader,&code) && !code);
    CloseHandle(reader);
    CloseHandle(c.offer);
    CloseHandle(c.received);
    return 0;
}

int wmain(void)
{
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    CHECK(MFStartup(MF_VERSION,MFSTARTUP_LITE)==S_OK);
    CHECK(!samples() && !lookahead() && !threaded());
    CHECK(MFShutdown()==S_OK);
    CoUninitialize();
    puts("NV12 pool, sample references, lookahead and 4096 asynchronous releases OK");
    return 0;
}
