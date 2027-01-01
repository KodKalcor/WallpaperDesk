#include "stream.h"
#include <stdlib.h>

// Declared in mfidl.h by the Windows SDK, exported by mfplat on Windows 11.
HRESULT WINAPI MFCreateMFByteStreamOnStream(IStream *, IMFByteStream **);

// Keep a reference to the exact local file that passed the format and identity checks.
typedef struct {
    IStream stream;
    LONG refs;
    HANDLE file;
    SRWLOCK lock;
    uint64_t cursor;
    size_t skip_at;
} Local;

static ULONG STDMETHODCALLTYPE retain(IStream *self)
{
    return InterlockedIncrement(&((Local *)self)->refs);
}
static ULONG STDMETHODCALLTYPE release(IStream *self)
{
    Local *p=(Local *)self;
    LONG refs=InterlockedDecrement(&p->refs);
    if (!refs) {
        CloseHandle(p->file);
        free(p);
    }
    return refs;
}
static HRESULT STDMETHODCALLTYPE query(IStream *self, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out=nullptr;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_ISequentialStream)
        && !IsEqualIID(iid,&IID_IStream)) return E_NOINTERFACE;
    retain(self);
    *out=self;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE read_bytes(IStream *self, void *dst, ULONG count, ULONG *out)
{
    Local *p=(Local *)self;
    DWORD got=0;
    AcquireSRWLockExclusive(&p->lock);
    BOOL ok=ReadFile(p->file,dst,count,&got,nullptr);
    if (ok && p->skip_at) {
        // Request the full first Opus block from Media Foundation. Its
        // built-in pre-skip can remove samples from the wrong end of that
        // block. Only the decoder's buffer changes, never the source file.
        // Treat each byte separately so split reads and seeks agree.
        if (p->cursor<=p->skip_at+1) {
            for (size_t i=p->skip_at;i<=p->skip_at+1;i++)
                if (i>=p->cursor && i-p->cursor<got) ((BYTE *)dst)[(size_t)(i-p->cursor)]=0;
        }
        p->cursor+=got;
    }
    ReleaseSRWLockExclusive(&p->lock);
    if (out) *out=got;
    return !ok ? STG_E_READFAULT : got<count ? S_FALSE : S_OK;
}
static HRESULT STDMETHODCALLTYPE seek(IStream *self, LARGE_INTEGER offset, DWORD origin, ULARGE_INTEGER *pos)
{
    Local *p=(Local *)self;
    LARGE_INTEGER result;
    if (origin > STREAM_SEEK_END) return STG_E_INVALIDFUNCTION;
    AcquireSRWLockExclusive(&p->lock);
    BOOL ok=SetFilePointerEx(p->file,offset,&result,origin);
    if (ok) p->cursor=(uint64_t)result.QuadPart;
    ReleaseSRWLockExclusive(&p->lock);
    if (!ok) return STG_E_SEEKERROR;
    if (pos) pos->QuadPart=(uint64_t)result.QuadPart;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE stat_stream(IStream *self, STATSTG *s, DWORD flags)
{
    (void)flags;
    if (!s) return E_POINTER;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(((Local *)self)->file,&size)) return STG_E_READFAULT;
    *s=(STATSTG){.type=STGTY_STREAM,.grfMode=STGM_READ};
    s->cbSize.QuadPart=(uint64_t)size.QuadPart;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE deny_write(IStream *a, const void *b, ULONG c, ULONG *d)
{
    (void)a; (void)b; (void)c; (void)d;
    return STG_E_ACCESSDENIED;
}
static HRESULT STDMETHODCALLTYPE deny_size(IStream *a, ULARGE_INTEGER b)
{
    (void)a; (void)b;
    return STG_E_ACCESSDENIED;
}
static HRESULT STDMETHODCALLTYPE no_copy(IStream *a,IStream *b,ULARGE_INTEGER c,
                                         ULARGE_INTEGER *d,ULARGE_INTEGER *e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE no_commit(IStream *a,DWORD b)
{
    (void)a; (void)b;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE no_revert(IStream *a)
{
    (void)a;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE no_lock(IStream *a,ULARGE_INTEGER b,ULARGE_INTEGER c,DWORD d)
{
    (void)a; (void)b; (void)c; (void)d;
    return STG_E_INVALIDFUNCTION;
}
static HRESULT STDMETHODCALLTYPE no_clone(IStream *a,IStream **b)
{
    (void)a; (void)b;
    return E_NOTIMPL;
}

static IStreamVtbl methods={query,retain,release,read_bytes,deny_write,seek,deny_size,
                            no_copy,no_commit,no_revert,no_lock,no_lock,stat_stream,no_clone};

static bool read_at(void *file,uint64_t offset,void *dst,size_t bytes)
{
    LARGE_INTEGER at={.QuadPart=(LONGLONG)offset};
    DWORD got=0;
    return bytes<=MAXDWORD && SetFilePointerEx(file,at,nullptr,FILE_BEGIN) &&
           ReadFile(file,dst,(DWORD)bytes,&got,nullptr) && got==bytes;
}

static WdMp4Input metadata(HANDLE file)
{
    // The source reader can still be reading from the shared file pointer.
    // Reopen the same file object with an independent position, not by name.
    HANDLE copy=ReOpenFile(file,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,0);
    if (copy==INVALID_HANDLE_VALUE) return (WdMp4Input){};
    LARGE_INTEGER size;
    if (GetFileSizeEx(copy,&size) && size.QuadPart>0)
        return (WdMp4Input){copy,(uint64_t)size.QuadPart,read_at};
    CloseHandle(copy);
    return (WdMp4Input){};
}

int64_t wd_stream_duration(HANDLE file,int64_t movie,bool matroska)
{
    WdMp4Input input=metadata(file);
    if (input.context) {
        if (matroska) {
            unsigned char prefix[WD_MKV_PREFIX];
            size_t n=input.length<sizeof(prefix) ? (size_t)input.length : sizeof(prefix);
            if (read_at(input.context,0,prefix,n)) movie=wd_mkv_video_time(prefix,n,input.length,movie);
        } else movie=wd_mp4_video_time(input,movie);
        CloseHandle(input.context);
    }
    return movie;
}

WdMp4Edit wd_stream_audio_edit(HANDLE file)
{
    WdMp4Input input=metadata(file);
    WdMp4Edit edit=wd_mp4_audio_edit(input);
    if (input.context) CloseHandle(input.context);
    return edit;
}

static HRESULT create_stream(HANDLE file,IMFByteStream **out,bool *matroska,WdMkvAudio *timing)
{
    *out=nullptr;
    BYTE header[12];
    DWORD read=0;
    if (!ReadFile(file,header,sizeof(header),&read,nullptr) || read!=sizeof(header) ||
        SetFilePointer(file,0,nullptr,FILE_BEGIN)!=0) return WD_E_FORMAT;
    bool ebml=!memcmp(header,"\x1a\x45\xdf\xa3",4);
    if (!ebml && memcmp(header+4,"ftyp",4)) return WD_E_FORMAT;
    if (matroska) *matroska=ebml;
    Local *s=calloc(1,sizeof(*s));
    if (!s) return E_OUTOFMEMORY;
    if (!DuplicateHandle(GetCurrentProcess(),file,GetCurrentProcess(),&s->file,0,FALSE,DUPLICATE_SAME_ACCESS)) {
        free(s);
        return E_FAIL;
    }
    s->stream.lpVtbl=&methods;
    s->refs=1;
    if (ebml && timing) {
        WdMp4Input input=metadata(file);
        if (input.context) {
            unsigned char prefix[WD_MKV_PREFIX];
            size_t n=input.length<sizeof(prefix) ? (size_t)input.length : sizeof(prefix);
            if (read_at(input.context,0,prefix,n)) {
                *timing=wd_mkv_audio(prefix,n,input.length);
                s->skip_at=timing->skip_at;
            }
            CloseHandle(input.context);
        }
    }
    HRESULT hr=MFCreateMFByteStreamOnStream(&s->stream,out);
    release(&s->stream);
    return hr;
}

HRESULT wd_stream(HANDLE file,IMFByteStream **out,bool *matroska)
{
    return create_stream(file,out,matroska,nullptr);
}

HRESULT wd_stream_pcm(HANDLE file,IMFByteStream **out,WdMkvAudio *timing)
{
    *timing=(WdMkvAudio){};
    return create_stream(file,out,nullptr,timing);
}
