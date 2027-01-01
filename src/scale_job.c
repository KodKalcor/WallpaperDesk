#include "scale_job.h"
#include "child.h"
#include <stdio.h>
#include <stdlib.h>

// Estimate a high-quality H.264 rate in bits/s. Bounded even on 4K60 input.
unsigned wd_scale_bitrate(int w,int h,int fps1000)
{
    uint64_t bits=(uint64_t)w*h*(fps1000>24000 ? fps1000 : 24000)/6500;
    return bits<2000000 ? 2000000 : bits>60000000 ? 60000000 : (unsigned)bits;
}

// Keep the size selector, keyboard shortcuts and disk check on the same
// conservative budget, including the audio allowance and final second.
uint64_t wd_scale_reserve(unsigned bitrate,int64_t duration)
{
    if (duration<=0 || duration>WD_SCALE_MAX_TIME) return UINT64_MAX;
    return ((uint64_t)bitrate+200000)*(uint64_t)(duration/WD_SECOND+1)/8;
}

static bool storage(const WCHAR *path)
{
    if (!CreateDirectoryW(path,nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS) return false;
    DWORD a=GetFileAttributesW(path);
    return a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_DIRECTORY) && !(a&FILE_ATTRIBUTE_REPARSE_POINT);
}

// The suggested name and the reusable copy always describe the same filter.
void wd_scale_filename(WCHAR name[static WD_SCALE_NAME],const WCHAR *path,int width,int height,WdDetail detail)
{
    const WCHAR *base=wd_basename(path);
    const WCHAR *dot=wcsrchr(base,L'.');
    int n=dot && dot>base ? (int)(dot-base) : (int)wcslen(base);
    if (n>158) n=158;
    if (n>0 && base[n-1]>=0xd800 && base[n-1]<=0xdbff) n--;
    const WCHAR *quality[]={L"мягко",L"баланс",L"чётко"};
    swprintf(name,WD_SCALE_NAME,L"%.*ls · %d×%d · %ls.mp4",n,base,width,height,quality[detail]);
}

static bool cache_path(WdScaleWork *w,const WdSource *source)
{
    WCHAR *dir=calloc(WD_PATH,sizeof(*dir));
    if (!dir) return false;
    WCHAR key[144],name[WD_SCALE_NAME];
    const WdStamp *stamp=&source->stamp;
    unsigned long long id[2];
    memcpy(id,stamp->id,sizeof(id));
    swprintf(key,WD_LEN(key),L"v1-%llx-%llx-%llx-%llx-%llx-%u",stamp->volume,id[0],id[1],stamp->modified,
             stamp->bytes,(unsigned)w->detail);
    wd_scale_filename(name,source->path,w->width,w->height,w->detail);
    bool ok=wd_data(dir,L"Upscaled") && storage(dir) && wd_join(dir,WD_PATH,dir,key) && storage(dir) &&
            wd_join(w->destination,WD_PATH,dir,name);
    free(dir);
    return ok;
}

static HRESULT prepare_path(WdScaleWork *w,WdEncode *e)
{
    bool reuse=!w->destination[0];
    if (reuse && !cache_path(w,&e->source)) return WD_E_STORE;
    WCHAR *file=nullptr;
    DWORD n=GetFullPathNameW(w->destination,WD_PATH,e->temporary,&file);
    if (!file || !n || n>=WD_PATH || wcslen(file)<5 || _wcsicmp(e->temporary+n-4,L".mp4") ||
        e->temporary[1]!=L':' || e->temporary[2]!=L'\\' || wcschr(e->temporary+2,L':') ||
        !wd_copy(w->destination,WD_PATH,e->temporary)) return E_INVALIDARG;
    WCHAR drive[]={e->temporary[0],L':',L'\\',0};
    if (GetDriveTypeW(drive)!=DRIVE_FIXED) return E_INVALIDARG;
    if (GetFileAttributesW(w->destination)!=INVALID_FILE_ATTRIBUTES) {
        if (!reuse) return HRESULT_FROM_WIN32(ERROR_FILE_EXISTS);
        w->cached=true;
        return S_OK;
    }
    GUID guid;
    WCHAR token[48];
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(&guid,token,WD_LEN(token))) return E_FAIL;
    *file=0;
    ULARGE_INTEGER available;
    if (!GetDiskFreeSpaceExW(e->temporary,&available,nullptr,nullptr)) return WD_E_STORE;
    uint64_t estimate=wd_scale_reserve(e->bitrate,e->source.duration);
    if (estimate>WD_SCALE_MAX_BYTES) return WD_E_TOO_BIG;
    if (available.QuadPart<estimate+16*1024*1024) return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
    size_t capacity=WD_PATH-(size_t)(file-e->temporary);
    if (capacity<wcslen(token)+WD_LEN(L".wd-.part.mp4")) return E_INVALIDARG;
    return swprintf(file,capacity,L".wd-%ls.part.mp4",token)>0 ? S_OK : E_INVALIDARG;
}

static HRESULT transcode(WdScaleWork *w,WdEncode *e,HANDLE map,HANDLE job)
{
    WCHAR args[96];
    swprintf(args,WD_LEN(args),L"--upscale %llu",(unsigned long long)(uintptr_t)map);
    HANDLE child;
    if (!wd_spawn(L"DeskVideo.exe",args,job,&map,1,&child)) return WD_E_CRASH;
    uint64_t stopping=0,deadline=w->sample ? GetTickCount64()+15000 : 0;
    DWORD result;
    for (;;) {
        result=WaitForSingleObject(child,w->sample ? 35 : 100);
        InterlockedExchange(&w->progress,InterlockedCompareExchange(&e->progress,0,0));
        InterlockedExchange(&w->frames,InterlockedCompareExchange(&e->frames,0,0));
        if (result!=WAIT_TIMEOUT) break;
        if (deadline && GetTickCount64()>=deadline) {
            TerminateProcess(child,ERROR_TIMEOUT);
            WaitForSingleObject(child,2000);
            CloseHandle(child);
            return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        }
        if (InterlockedCompareExchange(&w->cancel,0,0)) {
            InterlockedExchange(&e->cancel,1);
            if (!stopping) stopping=GetTickCount64()+(w->sample ? 350 : 3000);
            if (GetTickCount64()>=stopping) {
                TerminateProcess(child,ERROR_CANCELLED);
                result=WaitForSingleObject(child,2000);
                break;
            }
        }
    }
    CloseHandle(child);
    if (w->cancel) return HRESULT_FROM_WIN32(ERROR_CANCELLED);
    if (result!=WAIT_OBJECT_0 || e->result==E_PENDING) return WD_E_CRASH;
    return e->result;
}

// A successful import already decoded the movie and checked its metadata.
// Reuse that result only for the same file identity, size and write time.
// An unindexed MP4 (e.g. after removing its card) still needs a full probe.
static HRESULT indexed_copy(WdStore *db,const WCHAR *path,WdSource *out)
{
    WdStamp stamp;
    HANDLE file=wd_open_source(path,&stamp,nullptr);
    if (file==INVALID_HANDLE_VALUE) return WD_E_MOVED;
    int64_t id=0;
    HRESULT hr=wd_store_lookup(db,&stamp,&id);
    if (hr==S_OK) {
        hr=wd_store_get(db,id,out);
        if (SUCCEEDED(hr) && (memcmp(&stamp,&out->stamp,sizeof(stamp)) ||
            (wcscmp(path,out->path) && wd_changed(out)))) hr=WD_E_MOVED;
    }
    CloseHandle(file);
    return hr;
}

HRESULT wd_scale_run(WdScaleWork *w,WdStore *db)
{
    if (!w || !db || w->source<=0 || (unsigned)w->detail>=WD_DETAIL_COUNT ||
        w->sample>99 || (w->sample!=0)!=(w->pair!=nullptr) || (w->sample && w->destination[0]) ||
        (unsigned)w->target>=WD_SCALE_COUNT || w->destination[WD_PATH-1]) return E_INVALIDARG;
    HRESULT hr=E_OUTOFMEMORY;
    SECURITY_ATTRIBUTES sa={sizeof(sa),nullptr,TRUE};
    HANDLE job=nullptr;
    DWORD length=w->sample ? sizeof(WdFrameRequest) : sizeof(WdEncode);
    HANDLE map=CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,length,nullptr);
    WdEncode *e=map ? MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,length) : nullptr;
    WdSource *out=w->sample ? nullptr : calloc(1,sizeof(*out));
    WdPoster *poster=nullptr;
    WCHAR *temporary=nullptr;
    if (!e || (!out && !w->sample)) goto done;
    e->abi=WD_ENCODE_ABI;
    e->target=w->target;
    e->detail=w->detail;
    e->result=E_PENDING;
    hr=wd_store_get(db,w->source,&e->source);
    if (FAILED(hr)) goto done;
    if (e->source.kind!=WD_VIDEO || !wd_scale_dimensions(e->source.width,e->source.height,w->target,
                                                         &w->width,&w->height)) { hr=WD_E_TOO_BIG; goto done; }
    if (wd_changed(&e->source)) { hr=WD_E_MOVED; goto done; }
    e->width=(unsigned)w->width;
    e->height=(unsigned)w->height;
    e->bitrate=wd_scale_bitrate(w->width,w->height,e->source.fps1000);
    if (w->sample) {
        e->sample=w->sample;
        job=wd_job();
        if (!job) { hr=E_OUTOFMEMORY; goto done; }
        hr=transcode(w,e,map,job);
        if (FAILED(hr)) goto done;
        WdComparison *pair=&((WdFrameRequest *)e)->pair;
        int width=w->width<WD_PATCH_WIDTH ? w->width : WD_PATCH_WIDTH;
        int height=w->height<WD_PATCH_HEIGHT ? w->height : WD_PATCH_HEIGHT;
        if (pair->width!=width || pair->height!=height || e->sample_ms>3601000 ||
            e->frames!=1 || e->created) { hr=WD_E_VIDEO; goto done; }
        w->sample_ms=e->sample_ms;
        w->pair->width=width;
        w->pair->height=height;
        for (int i=0;i<2;i++)
            memcpy(w->pair->pixels[i],pair->pixels[i],(size_t)width*height*sizeof(uint32_t));
        goto done;
    }
    hr=prepare_path(w,e);
    if (FAILED(hr)) goto done;
    int64_t duration=e->source.duration;
    WdStamp original=e->source.stamp;
    if (w->cancel) { hr=HRESULT_FROM_WIN32(ERROR_CANCELLED); goto done; }
    if (w->cached) {
        hr=indexed_copy(db,w->destination,out);
        if (FAILED(hr)) goto done;
    }
    bool indexed=w->cached && hr==S_OK;
    if (!indexed) {
        job=wd_job();
        poster=calloc(1,sizeof(*poster));
        if (!job || !poster) { hr=E_OUTOFMEMORY; goto done; }
    }
    if (!w->cached) {
        // Keep ownership of the chosen path outside the writable child map.
        temporary=calloc(WD_PATH,sizeof(*temporary));
        if (!temporary) { hr=E_OUTOFMEMORY; goto done; }
        if (!wd_copy(temporary,WD_PATH,e->temporary)) { hr=E_INVALIDARG; goto done; }
        hr=transcode(w,e,map,job);
        if (FAILED(hr)) goto done;
    }
    // Probe the closed file with the same decoder used for wallpaper.
    // A canceled or unsupported export must not leave a visible library entry.
    if (!indexed) {
        if (!wd_copy(out->path,WD_PATH,w->cached ? w->destination : temporary)) { hr=E_INVALIDARG; goto done; }
        hr=wd_probe_source(job,out,poster,nullptr);
        if (FAILED(hr)) goto done;
    }
    if (out->kind!=WD_VIDEO || out->width!=w->width || out->height!=w->height ||
        llabs(out->duration-duration)>WD_SECOND/3) { hr=WD_E_VIDEO; goto done; }
    if (w->cancel) { hr=HRESULT_FROM_WIN32(ERROR_CANCELLED); goto done; }
    if (!w->cached) {
        if (!MoveFileExW(temporary,w->destination,MOVEFILE_WRITE_THROUGH)) {
            hr=HRESULT_FROM_WIN32(GetLastError());
            goto done;
        }
        e->created=0;
        wd_copy(out->path,WD_PATH,w->destination);
        if (wd_changed(out)) { hr=WD_E_MOVED; goto done; }
    }
    // Only attach provenance to a file produced by this job. An unindexed
    // cache hit could be an older movie or a replacement with the same name.
    if (!indexed) hr=w->cached ? wd_store_add(db,out,poster,0) :
        wd_store_add_render(db,out,poster,w->source,&original);
    if (hr==WD_E_DUPLICATE) hr=S_OK;
    if (SUCCEEDED(hr)) {
        w->output=out->id;
        InterlockedExchange(&w->progress,1000);
    }
done:
    if (job) CloseHandle(job);
    if (e) {
        if (e->created && temporary && *temporary) DeleteFileW(temporary);
        UnmapViewOfFile(e);
    }
    if (map) CloseHandle(map);
    free(temporary);
    free(out);
    free(poster);
    w->result=hr;
    return hr;
}
