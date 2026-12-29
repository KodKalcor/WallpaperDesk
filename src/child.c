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
    *process=nullptr;
    WCHAR *path=malloc(WD_PATH*sizeof(WCHAR)), *cmd=malloc(WD_PATH*sizeof(WCHAR));
    SIZE_T size=0;
    STARTUPINFOEXW si={.StartupInfo={.cb=sizeof(si)}};
    PROCESS_INFORMATION pi={};
    bool success=false, initialized=false;
    if (!path || !cmd || !wd_sibling(path,name)) goto done;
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
    free(path);
    return success;
}

HRESULT wd_child_open(WdChild *c,HANDLE job,const WdSource *s,WdLaunch o)
{
    if (!job || !s || !wd_fps_valid(o.fps) || (unsigned)o.fit>=WD_FIT_COUNT) return E_INVALIDARG;
    *c=(WdChild){.started=GetTickCount64()};
    SECURITY_ATTRIBUTES sa={sizeof(sa),nullptr,TRUE};
    DWORD size=sizeof(WdChannel)+(o.mode==WD_MODE_PROBE ? sizeof(WdPoster) : 0u);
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
    ch->fps=o.fps;
    ch->gpu=o.gpu;
    ch->source=*s;
    WCHAR args[160];
    swprintf(args,WD_LEN(args),L"--channel %llu %llu %llu",(unsigned long long)(uintptr_t)mapping,
             (unsigned long long)(uintptr_t)c->control,(unsigned long long)(uintptr_t)c->status);
    HANDLE list[]={mapping,c->control,c->status};
    const WCHAR *exe=s->kind==WD_VIDEO ? L"DeskVideo.exe" : L"DeskPhoto.exe";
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
    if (InterlockedExchange(&c->shared->volume,(LONG)volume)!=(LONG)volume) SetEvent(c->control);
}

void wd_child_control(WdChild *c,WdControl cmd,int fps)
{
    if (!c->shared) return;
    if (InterlockedExchange(&c->shared->fps,fps)!=fps ||
        InterlockedCompareExchange(&c->shared->control,cmd,cmd)!=(LONG)cmd) {
        InterlockedExchange(&c->shared->control,cmd);
        SetEvent(c->control);
    }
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
