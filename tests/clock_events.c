// Real window notifications on a non-interactive desktop. The helper owns
// both popups. No window here can be created on the user's desktop.
#include "clock_events.h"
#include <stdio.h>

enum { TILES=WM_APP+303 };
static HDESK saved,desk;
static HANDLE job,process;
static DWORD thread;
static HWINEVENTHOOK shown,moved;
static bool seam;

static bool isolated(const WCHAR *name)
{
    WCHAR actual[96];
    HDESK current=GetThreadDesktop(GetCurrentThreadId());
    return current && GetUserObjectInformationW(current,UOI_NAME,actual,sizeof(actual),nullptr) &&
        !wcsncmp(name,L"WdClock-",8) && !wcscmp(actual,name);
}

int wd_clock_panels(WCHAR *name)
{
    if (!isolated(name)) return 2;
    HINSTANCE instance=GetModuleHandleW(nullptr);
    HWND a=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,320,360,nullptr,nullptr,instance,nullptr);
    HWND b=CreateWindowW(L"STATIC",L"",WS_POPUP,320,0,320,360,nullptr,nullptr,instance,nullptr);
    if (!a || !b) return 1;
    ShowWindow(a,SW_SHOWNOACTIVATE);
    MSG msg;
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        if (msg.message==TILES) {
            if (msg.wParam) {
                if (!MoveWindow(b,320,0,320,360,FALSE)) return 1;
                ShowWindow(b,SW_SHOWNOACTIVATE);
            } else if (msg.lParam) {
                if (!MoveWindow(b,321,0,319,360,FALSE)) return 1;
            } else ShowWindow(b,SW_HIDE);
        } else DispatchMessageW(&msg);
    }
    DestroyWindow(a);
    DestroyWindow(b);
    return 0;
}

void wd_clock_close(void)
{
    if (shown) UnhookWinEvent(shown);
    if (moved) UnhookWinEvent(moved);
    if (process) {
        if (WaitForSingleObject(process,0)==WAIT_TIMEOUT) {
            PostThreadMessageW(thread,WM_QUIT,0,0);
            WaitForSingleObject(process,1000);
        }
        CloseHandle(process);
    }
    if (job) CloseHandle(job);
    if (app.window) DestroyWindow(app.window);
    if (saved) SetThreadDesktop(saved);
    if (desk) CloseDesktop(desk);
}

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr,"events:%d %s (Win32 %lu)\n", \
    __LINE__,#x,GetLastError()); return false; } } while (0)

bool wd_clock_open(void)
{
    WCHAR name[96],path[WD_PATH],args[240];
    swprintf(name,WD_LEN(name),L"WdClock-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    saved=GetThreadDesktop(GetCurrentThreadId());
    desk=CreateDesktopW(name,nullptr,nullptr,0,DESKTOP_CREATEWINDOW|DESKTOP_READOBJECTS|
        DESKTOP_WRITEOBJECTS|DESKTOP_ENUMERATE|DESKTOP_HOOKCONTROL,nullptr);
    REQUIRE(saved && desk && SetThreadDesktop(desk) && isolated(name));
    DWORD n=GetModuleFileNameW(nullptr,path,WD_LEN(path));
    REQUIRE(n && n<WD_LEN(path));
    REQUIRE(swprintf(args,WD_LEN(args),L"clock --panels %ls",name)>0);
    STARTUPINFOW start={.cb=sizeof(start),.lpDesktop=name};
    PROCESS_INFORMATION pi={};
    job=wd_job();
    REQUIRE(job && CreateProcessW(path,args,nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,
                                  nullptr,nullptr,&start,&pi));
    thread=pi.dwThreadId;
    process=pi.hProcess;
    bool started=AssignProcessToJobObject(job,process) && ResumeThread(pi.hThread)!=MAXDWORD;
    CloseHandle(pi.hThread);
    if (!started) TerminateProcess(process,1);
    REQUIRE(started);

    WINEVENTPROC event;
    WNDCLASSW cls={.lpszClassName=L"WdClockListener",.hInstance=GetModuleHandleW(nullptr)};
    wd_clock_handlers(&event,&cls.lpfnWndProc);
    REQUIRE(RegisterClassW(&cls));
    app.window=CreateWindowW(cls.lpszClassName,nullptr,0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,nullptr);
    REQUIRE(app.window);
    DWORD flags=WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS;
    shown=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_HIDE,nullptr,event,pi.dwProcessId,0,flags);
    moved=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,nullptr,event,pi.dwProcessId,0,flags);
    REQUIRE(shown && moved);
    return true;
}

static bool notifications(void)
{
    MSG msg;
    while (PeekMessageW(&msg,app.window,0,0,PM_REMOVE)) DispatchMessageW(&msg);
    if (!app.rescan) return false;
    wd_visibility(app.displays,app.count,app.covered,&app.fullscreen);
    app.rescan=false;
    return true;
}

bool wd_clock_change(bool cover)
{
    // The test sleeps between covers. Drain any trailing notification
    // queued by the preceding show or move, as the normal pump would.
    notifications();
    REQUIRE(WaitForSingleObject(process,0)==WAIT_TIMEOUT && app.covered[0]!=cover);
    REQUIRE(!app.rescan);
    if (!cover) seam=!seam;
    int64_t before=wd_clock();
    REQUIRE(PostThreadMessageW(thread,TILES,cover,seam));
    // The real handler batches window changes. Never poll for coverage to
    // compensate for an absent notification or an unarmed controller timer.
    while (!notifications() || app.covered[0]!=cover) {
        REQUIRE(wd_clock()-before<1200*WD_MS_100NS);
        REQUIRE(MsgWaitForMultipleObjectsEx(1,&process,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE)!=WAIT_OBJECT_0);
    }
    printf("Window event %s in %.2f ms, mask %d/%d\n",cover ? "tiled" : seam ? "1px seam" : "hide",
           (wd_clock()-before)/10000.,app.covered[0],app.covered[1]);
    REQUIRE(app.covered[0]==cover && !app.covered[1]);
    return true;
}

bool wd_clock_drag(void)
{
    // Alternate adjacent tiles and a 1px seam. Check the last position and
    // bound the number of window enumerations, even when requests arrive
    // faster than the compositor can draw them.
    unsigned scans=0;
    uint64_t start=wd_clock_ms();
    for (unsigned i=0;i<101;i++) {
        REQUIRE(PostThreadMessageW(thread,TILES,!(i&1),1));
        Sleep(3);
        scans+=notifications();
    }
    uint64_t ended=wd_clock_ms();
    while (wd_clock_ms()<ended+200) {
        MsgWaitForMultipleObjectsEx(1,&process,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        scans+=notifications();
    }
    printf("Window drag: 101 changes in %llu ms, %u scans\n",(unsigned long long)(ended-start),scans);
    REQUIRE(scans && scans<=3+(ended-start)/40);
    REQUIRE(app.covered[0] && !app.covered[1] && !app.hook_pending);
    return wd_clock_change(false);
}
