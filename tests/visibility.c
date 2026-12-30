#include "desktop.h"
#include <stdio.h>

// Never call SwitchDesktop. Only this process and its inspector use this desktop.
static bool isolated(const WCHAR *name)
{
    WCHAR actual[128];
    HDESK desktop=GetThreadDesktop(GetCurrentThreadId());
    return desktop && GetUserObjectInformationW(desktop,UOI_NAME,actual,sizeof(actual),nullptr) &&
        !wcsncmp(name,L"WdVisibility-",13) && !wcscmp(actual,name);
}

static int inspect(void)
{
    WdOutput panels[]={
        {.bounds={30,30,512,320},.work={30,30,512,300}},
        {.bounds={542,30,512,320},.work={542,30,512,300}}
    };
    bool covered[2],full;
    wd_visibility(panels,2,covered,&full);
    return 32+covered[0]+2*covered[1]+4*full;
}

static bool check(WCHAR *name,unsigned expected)
{
    WCHAR path[WD_PATH],args[240];
    DWORD size=GetModuleFileNameW(nullptr,path,WD_LEN(path));
    if (!size || size>=WD_LEN(path) || swprintf(args,WD_LEN(args),L"visibility --inspect %ls",name)<0)
        return false;
    STARTUPINFOW start={.cb=sizeof(start),.lpDesktop=name};
    PROCESS_INFORMATION process={};
    if (!CreateProcessW(path,args,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&start,&process))
        return false;
    CloseHandle(process.hThread);
    DWORD code=0;
    bool ok=WaitForSingleObject(process.hProcess,5000)==WAIT_OBJECT_0 &&
            GetExitCodeProcess(process.hProcess,&code) && code==32+expected;
    CloseHandle(process.hProcess);
    if (!ok) fprintf(stderr,"coverage mask expected %u, inspector code %lu\n",expected,code);
    return ok;
}

static HWND panel(DWORD ex,int x,int y,int w,int h)
{
    HWND window=CreateWindowExW(ex,L"STATIC",L"",WS_POPUP,x,y,w,h,nullptr,nullptr,
                                GetModuleHandleW(nullptr),nullptr);
    if (window) ShowWindow(window,SW_SHOWNOACTIVATE);
    return window;
}

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr,"visibility:%d %s\n",__LINE__,#expr); return 1; } } while (0)
static int exercise(WCHAR *name)
{
    CHECK(isolated(name));
    HWND left=panel(0,30,30,256,300),right=panel(0,286,30,256,300);
    CHECK(left && right);
    CHECK(inspect()==32); // A controller never counts its own windows.
    CHECK(check(name,1));
    CHECK(MoveWindow(right,287,30,255,300,FALSE));
    CHECK(check(name,0));
    CHECK(MoveWindow(right,285,30,257,300,FALSE));
    CHECK(check(name,1));
    ShowWindow(left,SW_HIDE);
    CHECK(check(name,0));
    ShowWindow(left,SW_SHOWNOACTIVATE);
    HWND other=panel(0,542,30,512,300);
    CHECK(other && check(name,3));
    HRGN hole=CreateRectRgn(200,40,204,44),region=CreateRectRgn(0,0,512,300);
    CHECK(hole && region && CombineRgn(region,region,hole,RGN_DIFF)==COMPLEXREGION);
    DeleteObject(hole);
    CHECK(SetWindowRgn(other,region,FALSE) && check(name,1));
    CHECK(SetWindowRgn(other,CreateRectRgn(128,0,512,300),FALSE) && check(name,1));
    HWND strip=panel(0,542,30,128,300);
    CHECK(strip && check(name,3));
    CHECK(DestroyWindow(other) && DestroyWindow(strip) && DestroyWindow(left));
    HWND transparent=panel(WS_EX_TRANSPARENT,30,30,256,300);
    HWND passive=panel(WS_EX_NOACTIVATE,30,30,256,300);
    HWND alpha=panel(WS_EX_LAYERED,30,30,256,300);
    CHECK(transparent && passive && alpha && SetLayeredWindowAttributes(alpha,0,210,LWA_ALPHA));
    CHECK(check(name,0));
    CHECK(SetLayeredWindowAttributes(alpha,0,255,LWA_ALPHA) && check(name,1));
    CHECK(SetLayeredWindowAttributes(alpha,RGB(55,20,50),255,LWA_COLORKEY) && check(name,0));
    CHECK(DestroyWindow(alpha) && DestroyWindow(passive) && DestroyWindow(transparent));
    CHECK(DestroyWindow(right) && check(name,0));
    puts("Private desktop: visible frames, seams, 2 outputs, holes, clipping, opacity and own windows OK");
    return 0;
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    if (argc==3 && !wcscmp(argv[1],L"--inspect"))
        return isolated(argv[2]) ? inspect() : 1;
    if (argc!=1) return 1;
    WCHAR name[96];
    swprintf(name,WD_LEN(name),L"WdVisibility-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    HDESK saved=GetThreadDesktop(GetCurrentThreadId());
    HDESK desktop=CreateDesktopW(name,nullptr,nullptr,0,
        DESKTOP_CREATEWINDOW|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS|DESKTOP_ENUMERATE,nullptr);
    if (!desktop || !SetThreadDesktop(desktop)) {
        if (desktop) CloseDesktop(desktop);
        puts("Private desktop unavailable");
        return 77;
    }
    int result=exercise(name);
    if (!SetThreadDesktop(saved) || !CloseDesktop(desktop)) return 1;
    return result;
}
