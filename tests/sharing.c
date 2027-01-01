#include "child.h"
#include <stdio.h>
#include <stdlib.h>

// Lock a private copy only. Read the host's attempt counter so the test
// cannot accidentally pass by unlocking before CreateProcess completes.
#define CHECK(e) do { if (!(e)) { fprintf(stderr,"sharing:%d %s (win=%lu)\n", \
    __LINE__,#e,GetLastError()); goto cleanup; } } while (0)

enum Scenario { RELEASE, CANCEL, KEEP, REPLACE };

static bool locked(HANDLE job,WdSource *source,enum Scenario action)
{
    WdChild child={};
    bool ok=false;
    HANDLE lock=CreateFileW(source->path,GENERIC_READ | FILE_WRITE_ATTRIBUTES,0,nullptr,
                            OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    CHECK(lock!=INVALID_HANDLE_VALUE);
    HANDLE reader=INVALID_HANDLE_VALUE;
    CHECK(wd_source_file(source,&reader)==WD_E_BUSY && reader==INVALID_HANDLE_VALUE);
    CHECK(wd_child_open(&child,job,source,(WdLaunch){
        .mode=WD_MODE_TEST,.bounds={0,0,320,180},.fps=30,.fit=WD_COVER,.translucent=true})==S_OK);
    WdChannel *ch=child.shared;
    WdTimings *stats=(WdTimings *)(ch+1);
    uint64_t limit=GetTickCount64()+4000;
    while (stats->open_waits<3 && ch->state==WD_LOADING && GetTickCount64()<limit) Sleep(1);
    CHECK(stats->open_waits>=3 && ch->state==WD_LOADING && ch->frames==0);
    uint64_t then=GetTickCount64();
    if (action==CANCEL) {
        wd_child_control(&child,WD_STOP,30);
        CHECK(WaitForSingleObject(child.process,2000)==WAIT_OBJECT_0 && ch->state==WD_FINISHED);
        CHECK(stats->open_waits<6);
    } else {
        if (action==REPLACE) {
            // The producer has changed the file during the wait. The
            // original library stamp must still be checked after release.
            ULARGE_INTEGER changed={.QuadPart=source->stamp.modified+10*WD_SECOND};
            FILETIME other={changed.LowPart,changed.HighPart};
            CHECK(SetFileTime(lock,nullptr,nullptr,&other));
        }
        if (action!=KEEP) {
            CloseHandle(lock);
            lock=INVALID_HANDLE_VALUE;
        }
        CHECK(WaitForSingleObject(child.status,WD_READY_MS)==WAIT_OBJECT_0);
        if (action==RELEASE) {
            CHECK(ch->state==WD_PREPARED && ch->opacity==0);
            wd_child_control(&child,WD_SHOW,30);
            CHECK(WaitForSingleObject(child.status,WD_READY_MS)==WAIT_OBJECT_0);
            CHECK(ch->state==WD_PLAYING && ch->frames>0 && ch->opacity==255);
        } else {
            CHECK(ch->state==WD_FAILED && ch->frames==0);
            CHECK(ch->result==(action==KEEP ? WD_E_BUSY : WD_E_MOVED));
            if (action==KEEP) CHECK(stats->open_waits==6);
        }
    }
    printf("case %u, %ld waits, %llu ms, state %ld, result %08lx\n",(unsigned)action,
           stats->open_waits,(unsigned long long)(GetTickCount64()-then),ch->state,(DWORD)ch->result);
    ok=true;
cleanup:
    if (lock!=INVALID_HANDLE_VALUE) CloseHandle(lock);
    wd_child_close(&child,true);
    return ok;
}

int wmain(int argc,WCHAR **argv)
{
    if (argc!=2) return 2;
    wd_initialize();
    int result=1;
    HANDLE job=wd_job();
    WdSource *source=calloc(1,sizeof(*source));
    WdPoster *poster=calloc(1,sizeof(*poster));
    WCHAR dir[WD_PATH],name[120],image[WD_PATH]={};
    bool made=false;
    WdKind kind;
    CHECK(job && source && poster && wd_file_kind(argv[1],&kind));
    DWORD n=GetFullPathNameW(L".",WD_PATH,dir,nullptr);
    CHECK(n && n<WD_PATH);
    swprintf(name,WD_LEN(name),L"sharing-%lu-%llu.%ls",GetCurrentProcessId(),
             GetTickCount64(),kind==WD_PHOTO ? L"png" : L"mp4");
    CHECK(wd_join(image,WD_PATH,dir,name) && CopyFileW(argv[1],image,TRUE));
    made=true;
    CHECK(SetFileAttributesW(image,FILE_ATTRIBUTE_NORMAL));
    CHECK(wd_copy(source->path,WD_PATH,image));
    CHECK(wd_probe_source(job,source,poster,nullptr)==S_OK);
    source->id=1;
    CHECK(locked(job,source,RELEASE));
    CHECK(locked(job,source,CANCEL));
    CHECK(locked(job,source,KEEP));
    CHECK(locked(job,source,REPLACE));
    result=0;
cleanup:
    if (job) CloseHandle(job);
    if (made && !DeleteFileW(image)) result=1;
    free(poster);
    free(source);
    return result;
}
