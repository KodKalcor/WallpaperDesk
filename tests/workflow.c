#include "ipc.h"
#include "child.h"
#include <stdio.h>
#include <stdlib.h>
#include <wtsapi32.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"Line %d: %s (%lu)\n",__LINE__,#test,GetLastError()); goto cleanup; } } while (0)
static WdStatus snapshot;

static bool request(WdCommand command)
{
    return SUCCEEDED(wd_call(command,&snapshot));
}

static bool wait_for(int64_t id,WdReason reason,DWORD timeout)
{
    uint64_t end=GetTickCount64()+timeout;
    do {
        if (request((WdCommand){}) && snapshot.count && snapshot.screen[0].reason==reason &&
            snapshot.screen[0].asset.id==id && !snapshot.screen[0].pending) return true;
        Sleep(10);
    } while (GetTickCount64()<end);
    WdScreen *a=&snapshot.screen[0];
    fprintf(stderr,"expected %lld/%d got %lld/%d pending %lld code %08lx\n",
            id,reason,a->asset.id,a->reason,a->pending,(DWORD)a->error);
    return false;
}

static bool apply(int64_t id)
{
    return request((WdCommand){.op=WD_SET,.topology=snapshot.topology,
                               .asset={.id=id,.fit=WD_COVER}});
}

static bool mode(WdManual value)
{
    return request((WdCommand){.op=WD_GLOBAL,.manual=value});
}

static bool notify_session(HANDLE process,WPARAM event)
{
    HWND w=nullptr;
    DWORD pid;
    while ((w=FindWindowExW(nullptr,w,WD_CONTROLLER,nullptr))) {
        if (GetWindowThreadProcessId(w,&pid) && pid==GetProcessId(process)) {
            DWORD_PTR result=0;
            return SendMessageTimeoutW(w,WM_WTSSESSION_CHANGE,event,0,SMTO_ABORTIFHUNG,500,&result)!=0;
        }
    }
    return false;
}

static bool start(HANDLE *process)
{
    if (!wd_spawn(L"WallpaperDesk.exe",L"--tray",nullptr,nullptr,0,process)) return false;
    for (int i=0;i<200;i++) {
        if (request((WdCommand){}) && snapshot.pid==GetProcessId(*process)) return true;
        if (WaitForSingleObject(*process,15)!=WAIT_TIMEOUT) break;
    }
    return false;
}

static void stop(HANDLE *process)
{
    if (!*process) return;
    if (request((WdCommand){}) && snapshot.pid==GetProcessId(*process))
        request((WdCommand){.op=WD_QUIT});
    if (WaitForSingleObject(*process,2000)!=WAIT_OBJECT_0) {
        TerminateProcess(*process,1);
        WaitForSingleObject(*process,500);
    }
    CloseHandle(*process);
    *process=nullptr;
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 1;
    int result=1;
    HANDLE controller=nullptr,other=nullptr,job=wd_job();
    WdPoster *p=calloc(1,sizeof(*p));
    WdSource *s=calloc(1,sizeof(*s));
    WdStore *db=nullptr;
    WCHAR dir[WD_PATH],name[120],temp[WD_PATH]={};
    WdImage pixels={};
    CHECK(s && p && job && GetFullPathNameW(L".",WD_PATH,dir,nullptr));
    swprintf(name,WD_LEN(name),L"workflow-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(wd_join(dir,WD_PATH,dir,name) && CreateDirectoryW(dir,nullptr));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    CHECK(!request((WdCommand){}));
    db=wd_store_open();
    CHECK(db);
    for (int i=1;i<=3;i++) {
        *s=(WdSource){};
        swprintf(name,WD_LEN(name),L"тест %d.png",i);
        CHECK(wd_join(s->path,WD_PATH,dir,name));
        CHECK(wd_image_new(&pixels,144,90,RGB(70*i,32,55)));
        CHECK(SUCCEEDED(wd_image_save(&pixels,s->path)));
        wd_image_free(&pixels);
        CHECK(wd_probe_source(job,s,p,nullptr)==S_OK);
        CHECK(wd_store_add(db,s,p,0)==S_OK && s->id==i);
    }
    if (argc>1) {
        *s=(WdSource){};
        CHECK(GetFullPathNameW(argv[1],WD_PATH,s->path,nullptr));
        CHECK(wd_probe_source(job,s,p,nullptr)==S_OK && s->kind==WD_VIDEO);
        CHECK(wd_store_add(db,s,p,0)==S_OK && s->id==4);
    }
    CHECK(start(&controller));
    CHECK(snapshot.count>0 && snapshot.screen[0].available);
    CHECK(wd_spawn(L"WallpaperDesk.exe",L"--tray",nullptr,nullptr,0,&other));
    CHECK(WaitForSingleObject(other,2000)==WAIT_OBJECT_0);
    CloseHandle(other);
    other=nullptr;
    CHECK(apply(1) && wait_for(1,WD_OK,4000));
    CHECK(snapshot.screen[0].frames==1 && snapshot.screen[0].requests==0);
    CHECK(apply(2) && apply(1) && apply(3) && wait_for(3,WD_OK,4000));
    CHECK(wd_store_assignment(db,L"unknown").id==0);
    CHECK(wd_store_delete(db,3)==WD_E_ACTIVE);
    CHECK(mode(WD_PAUSE) && wait_for(3,WD_MANUAL,1000));
    CHECK(apply(2) && snapshot.screen[0].pending==2 && snapshot.screen[0].asset.id==3);
    CHECK(request((WdCommand){.op=WD_CANCEL}) && !snapshot.screen[0].pending);
    CHECK(notify_session(controller,WTS_SESSION_LOCK) && wait_for(3,WD_SESSION,1000));
    CHECK(snapshot.screen[0].pid==0);
    CHECK(notify_session(controller,WTS_SESSION_UNLOCK) && wait_for(3,WD_MANUAL,1000));
    CHECK(!snapshot.screen[0].pid);
    CHECK(mode(WD_AUTO) && wait_for(3,WD_OK,4000));
    DWORD previous=snapshot.screen[0].pid;
    CHECK(wd_join(temp,WD_PATH,dir,L"тест 2.png") && DeleteFileW(temp));
    CHECK(apply(2) && wait_for(3,WD_OK,4000));
    CHECK(snapshot.screen[0].error==WD_E_MOVED && snapshot.screen[0].pid==previous);
    WdPlaylist list={.info={.name=L"Показ",.mode=WD_ONCE,.count=3},
                     .steps={{1,1,0,WD_COVER},{2,2,480,WD_CONTAIN},{3,1,900,WD_CENTER}}};
    CHECK(wd_list_save(db,&list)==S_OK);
    WdCommand play={.op=WD_PLAY_LIST,.asset={.id=list.info.id}};
    CHECK(request(play) && wait_for(1,WD_OK,4000));
    CHECK(snapshot.screen[0].playlist==list.info.id && snapshot.screen[0].position==1);
    CHECK(mode(WD_PAUSE) && wait_for(1,WD_MANUAL,1000));
    uint64_t remaining=snapshot.screen[0].remaining;
    Sleep(1150);
    CHECK(request((WdCommand){}));
    if (snapshot.screen[0].remaining!=remaining || snapshot.screen[0].pending)
        fprintf(stderr,"paused timer %llu -> %llu pending %lld incoming %lld\n",
                (unsigned long long)remaining,(unsigned long long)snapshot.screen[0].remaining,
                snapshot.screen[0].pending,snapshot.screen[0].incoming);
    CHECK(snapshot.screen[0].remaining==remaining && !snapshot.screen[0].pending);
    CHECK(mode(WD_AUTO) && wait_for(3,WD_OK,5500));
    CHECK(snapshot.screen[0].position==3 && snapshot.screen[0].asset.fit==WD_CENTER);
    Sleep(1200);
    CHECK(request((WdCommand){}) && snapshot.screen[0].ended && snapshot.screen[0].asset.id==3);
    CHECK(request((WdCommand){.op=WD_PREVIOUS}) && wait_for(1,WD_OK,5000));
    CHECK(snapshot.screen[0].position==1);
    stop(&controller);
    CHECK(start(&controller) && wait_for(1,WD_OK,5000));
    CHECK(snapshot.screen[0].playlist==list.info.id);
    CHECK(request((WdCommand){.op=WD_NEXT}) && wait_for(3,WD_OK,5000));
    CHECK(request((WdCommand){.op=WD_STOP_LIST}) && !snapshot.screen[0].playlist &&
          snapshot.screen[0].asset.id==3 && snapshot.screen[0].pid);
    CHECK(wd_list_delete(db,list.info.id,list.info.revision)==S_OK);
    WdPlaylist bad={.info={.name=L"Недоступно",.count=2},
                    .steps={{2,2,0,WD_COVER},{2,2,300,WD_COVER}}};
    CHECK(wd_list_save(db,&bad)==S_OK);
    play.asset.id=bad.info.id;
    previous=snapshot.screen[0].pid;
    CHECK(request(play) && wait_for(3,WD_OK,4000));
    CHECK(snapshot.screen[0].error==WD_E_MOVED && snapshot.screen[0].pid==previous &&
          snapshot.screen[0].playlist==0);
    CHECK(wd_list_delete(db,bad.info.id,bad.info.revision)==S_OK);
    CHECK(mode(WD_UNLOAD) && wait_for(3,WD_FORCED,1000) && snapshot.screen[0].pid==0);
    CHECK(apply(1) && snapshot.screen[0].pending==1);
    stop(&controller);
    CHECK(start(&controller) && wait_for(3,WD_OK,4000));
    if (argc>1) {
        CHECK(apply(4) && wait_for(4,WD_OK,8000));
        for (int n=0;n<12;n++) {
            Sleep(90);
            CHECK(mode(WD_PAUSE));
            Sleep(65);
            CHECK(request((WdCommand){}));
            int64_t requests=snapshot.screen[0].requests,frames=snapshot.screen[0].frames;
            Sleep(70);
            CHECK(request((WdCommand){}) && frames==snapshot.screen[0].frames &&
                  requests==snapshot.screen[0].requests);
            CHECK(mode(WD_AUTO));
            Sleep(135);
            CHECK(request((WdCommand){}) && snapshot.screen[0].frames>frames);
        }
        CHECK(mode(WD_UNLOAD) && wait_for(4,WD_FORCED,1000));
    }
    CHECK(request((WdCommand){.op=WD_CLEAR}) && wait_for(0,WD_EMPTY,1000));
    CHECK(!request((WdCommand){.op=WD_SET,.asset={.id=2},.topology=snapshot.topology+10}));
    stop(&controller);
    if (argc>1) CHECK(wd_store_delete(db,4)==S_OK);
    for (int i=1;i<=3;i++) {
        CHECK(wd_store_delete(db,i)==S_OK);
        if (i==2) continue;
        swprintf(name,WD_LEN(name),L"тест %d.png",i);
        CHECK(wd_join(temp,WD_PATH,dir,name) && DeleteFileW(temp));
    }
    wd_store_close(db);
    db=nullptr;
    CHECK(wd_data(temp,L"library.db") && DeleteFileW(temp));
    CHECK(RemoveDirectoryW(dir));
    puts("IPC, controller, import, supersession, pause, lock, rollback, persistence and shutdown OK");
    result=0;
cleanup:
    stop(&controller);
    if (other) CloseHandle(other);
    if (job) CloseHandle(job);
    wd_store_close(db);
    free(s);
    free(p);
    wd_image_free(&pixels);
    CoUninitialize();
    return result;
}
