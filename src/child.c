#include "child.h"
#include <stdio.h>
#include <stdlib.h>

HANDLE wd_job(void)
{
    HANDLE job=CreateJobObjectW(nullptr,nullptr);
    if (!job) return nullptr;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits={};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))) {
        CloseHandle(job);
        return nullptr;
    }
    return job;
}

bool wd_spawn(const WCHAR *name,const WCHAR *args,HANDLE job,HANDLE *handles,DWORD count,HANDLE *process)
{
    WCHAR *path=malloc(WD_PATH*sizeof(WCHAR));
    *process=nullptr;
    bool ok=path && wd_sibling(path,name) && wd_spawn_path(path,args,job,handles,count,process);
    free(path);
    return ok;
}

bool wd_spawn_path(const WCHAR *path,const WCHAR *args,HANDLE job,HANDLE *handles,DWORD count,HANDLE *process)
{
    *process=nullptr;
    WCHAR *cmd=malloc(WD_PATH*sizeof(WCHAR));
    SIZE_T size=0;
    STARTUPINFOEXW si={.StartupInfo={.cb=sizeof(si)}};
    PROCESS_INFORMATION pi={};
    bool success=false, initialized=false;
    if (!path || !cmd) goto done;
    if (wcslen(path)+wcslen(args)+4>=WD_PATH) goto done;
    swprintf(cmd,WD_PATH,L"\"%ls\" %ls",path,args);
    DWORD attributes=(job ? 1u : 0u)+(count ? 1u : 0u);
    if (attributes) {
        InitializeProcThreadAttributeList(nullptr,attributes,0,&size);
        si.lpAttributeList=malloc(size);
        if (!si.lpAttributeList || !InitializeProcThreadAttributeList(si.lpAttributeList,attributes,0,&size))
            goto done;
        initialized=true;
        if (count && !UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                         handles,count*sizeof(HANDLE),nullptr,nullptr)) goto done;
        if (job && !UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_JOB_LIST,
                                         &job,sizeof(job),nullptr,nullptr)) goto done;
    }
    if (!CreateProcessW(path,cmd,nullptr,nullptr,count!=0,EXTENDED_STARTUPINFO_PRESENT,
                        nullptr,nullptr,&si.StartupInfo,&pi)) goto done;
    CloseHandle(pi.hThread);
    *process=pi.hProcess;
    success=true;
done:
    if (initialized) DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    free(cmd);
    return success;
}

HRESULT wd_child_open(WdChild *c,HANDLE job,const WdSource *s,WdLaunch o)
{
    if (!job || !s || !wd_fps_valid(o.fps) || (unsigned)o.fit>=WD_FIT_COUNT) return E_INVALIDARG;
    if (!o.group.mask) {
        o.group=(WdGroup){.mode=WD_SINGLE,.mask=1,.panels={o.bounds}};
    }
    if ((unsigned)o.group.mode>WD_SPAN || o.group.mask>=(1u<<WD_MAX_OUTPUTS) ||
        (o.active&~o.group.mask) || (o.group.mode==WD_SINGLE && (o.group.mask&(o.group.mask-1u))) ||
        (o.group.mode!=WD_SINGLE && (o.mode==WD_MODE_PROBE || o.mode==WD_MODE_PREVIEW))) return E_INVALIDARG;
    unsigned active=o.active ? o.active : o.group.mask;
    *c=(WdChild){.started=wd_clock_ms()};
    SECURITY_ATTRIBUTES sa={sizeof(sa),nullptr,TRUE};
    DWORD size=wd_channel_size(o.mode);
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,size,nullptr);
    if (!mapping) return E_OUTOFMEMORY;
    c->shared=MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,size);
    c->control=CreateEventW(&sa,FALSE,FALSE,nullptr);
    c->status=CreateEventW(&sa,FALSE,FALSE,nullptr);
    if (!c->shared || !c->control || !c->status) goto fail;
    WdChannel *ch=c->shared;
    ch->version=WD_CHANNEL_VERSION;
    ch->mode=o.mode;
    ch->parent=o.parent;
    ch->bounds=o.bounds;
    ch->fit=o.fit;
    ch->matte=o.matte;
    ch->group=o.group;
    ch->control=wd_route(WD_STAGE,active,active,o.fps);
    ch->gpu=o.gpu;
    ch->resume_at=o.resume_at;
    ch->media_origin_ms=o.media_origin_ms;
    ch->translucent=o.translucent;
    ch->opacity=o.translucent ? 0 : 255;
    ch->gain=WD_UNITY;
    ch->source=*s;
    WCHAR args[160];
    swprintf(args,WD_LEN(args),L"--channel %llu %llu %llu",(unsigned long long)(uintptr_t)mapping,
             (unsigned long long)(uintptr_t)c->control,(unsigned long long)(uintptr_t)c->status);
    HANDLE list[]={mapping,c->control,c->status};
    const WCHAR *exe=s->kind==WD_VIDEO ? L"DeskVideo.exe" : L"DeskPhoto.exe";
#ifdef WD_CLOCK_TEST
    if (o.mode==WD_MODE_TEST && s->kind==WD_VIDEO) exe=L"wd_clock_host.exe";
#endif
    if (!wd_spawn(exe,args,job,list,WD_LEN(list),&c->process)) goto fail;
    CloseHandle(mapping);
    return S_OK;
fail:
    CloseHandle(mapping);
    wd_child_close(c,false);
    return s->kind==WD_VIDEO ? WD_E_DECODER : WD_E_CRASH;
}

void wd_child_volume(WdChild *c,unsigned volume)
{
    if (!c->shared || volume>100) return;
    // Until the first frame arrives the control event cancels the read.
    // The host checks volume just after publishing WD_PREPARED, so changes
    // made while loading need no signal and cannot cancel that frame.
    if (InterlockedExchange(&c->shared->volume,(LONG)volume)!=(LONG)volume &&
        c->shared->state!=WD_LOADING) SetEvent(c->control);
}

void wd_child_envelope(WdChild *c,uint64_t envelope)
{
    if (c->shared && InterlockedExchange64(&c->shared->envelope,(LONG64)envelope)!=(LONG64)envelope)
        SetEvent(c->control);
}

static void control(WdChild *c,LONG route)
{
    if (InterlockedExchange(&c->shared->control,route)!=route) SetEvent(c->control);
}

bool wd_child_seek(WdChild *c,uint64_t milliseconds,int64_t clock_ms)
{
    WdChannel *ch=c->shared;
    if (!ch || ch->source.kind!=WD_VIDEO ||
        ch->source.duration<=0 || milliseconds>3600000 ||
        milliseconds>=(uint64_t)ch->source.duration/WD_MS_100NS) return false;
    LONG state=ch->state,command=ch->control&255;
    if (!(state==WD_FROZEN && command==WD_FREEZE) &&
        !(state==WD_PREPARED && command==WD_STAGE)) return false;
    // The following route change signals the host, after the volume and
    // requested position have both been written. No extra wake is needed.
    InterlockedExchange64(&ch->media_origin_ms,clock_ms-(int64_t)milliseconds);
    InterlockedExchange(&ch->seek_ms_plus_one,(LONG)milliseconds+1);
    return true;
}

void wd_child_keep_time(WdChild *c)
{
    WdChannel *ch=c->shared;
    if (ch && ch->source.kind==WD_VIDEO && ch->state==WD_FROZEN && (ch->control&255)==WD_FREEZE)
        InterlockedCompareExchange(&ch->seek_ms_plus_one,-1,0);
}

void wd_child_route(WdChild *c,unsigned active,unsigned retain,int fps)
{
    if (!c->shared || !wd_fps_valid(fps) || (active&~retain) || (retain&~c->shared->group.mask)) return;
    // A second hold can supersede SHOW before the host handles it.
    if (!active && c->shared->seek_ms_plus_one==-1)
        InterlockedCompareExchange(&c->shared->seek_ms_plus_one,0,-1);
    control(c,wd_route(active ? WD_SHOW : WD_FREEZE,active,retain,fps));
}

void wd_child_control(WdChild *c,WdControl cmd,int fps)
{
    if (!c->shared) return;
    unsigned mask=c->shared->group.mask;
    control(c,wd_route(cmd,cmd==WD_SHOW ? mask : 0,mask,fps));
}

static DWORD WINAPI retire(void *data)
{
    HANDLE process=data;
    if (WaitForSingleObject(process,1200)==WAIT_TIMEOUT) {
        TerminateProcess(process,1);
        WaitForSingleObject(process,300);
    }
    CloseHandle(process);
    return 0;
}

void wd_child_close(WdChild *c, bool wait)
{
    if (c->process) {
        wd_child_control(c,WD_STOP,30);
        HANDLE thread=wait ? nullptr : CreateThread(nullptr,0,retire,c->process,0,nullptr);
        if (thread) CloseHandle(thread);
        else retire(c->process);
    }
    if (c->shared) UnmapViewOfFile(c->shared);
    if (c->control) CloseHandle(c->control);
    if (c->status) CloseHandle(c->status);
    *c=(WdChild){};
}

HRESULT wd_probe_source(HANDLE job,WdSource *s,WdPoster *poster,HANDLE cancel)
{
    if (!wd_file_kind(s->path,&s->kind)) return WD_E_FORMAT;
    WdChild c;
    HRESULT hr=wd_child_open(&c,job,s,(WdLaunch){.mode=WD_MODE_PROBE,.fps=30});
    if (FAILED(hr)) return hr;
    HANDLE list[]={c.status,c.process,cancel};
    DWORD result=WaitForMultipleObjects(cancel ? 3 : 2,list,FALSE,WD_READY_MS);
    if (result==WAIT_OBJECT_0+2) hr=E_ABORT;
    else if (result==WAIT_TIMEOUT) hr=WD_E_TIMEOUT;
    else if (c.shared->state==WD_FINISHED) {
        WdPoster *raw=(WdPoster *)(c.shared+1);
        if (raw->size && raw->size<=sizeof(raw->bytes) && c.shared->source.path[WD_PATH-1]==0) {
            *s=c.shared->source;
            poster->size=raw->size;
            memcpy(poster->bytes,raw->bytes,raw->size);
        } else hr=WD_E_MEDIA;
    } else if (c.shared->state==WD_FAILED) hr=c.shared->result;
    else hr=WD_E_CRASH;
    wd_child_close(&c,false);
    return hr;
}
