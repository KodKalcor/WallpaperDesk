// Measure the existing off-screen Windows UI without instrumentation in the player.
// Timings end after drawing and updating the accessible controls, before scanout.
#include "library.h"
#include <psapi.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"Line %d: %s (%lu)\n", \
    __LINE__,#test,GetLastError()); goto cleanup; } } while (0)
enum { records=10000, samples=200 };

static HANDLE timer;
static HWND window;

static bool delay(void)
{
    LARGE_INTEGER period={.QuadPart=-4000};
    return SetWaitableTimer(timer,&period,0,nullptr,nullptr,FALSE)
        && WaitForSingleObject(timer,2000)==WAIT_OBJECT_0;
}

static bool send_ui(HWND w,UINT message,WPARAM wp,LPARAM lp)
{
    DWORD_PTR result;
    return SendMessageTimeoutW(w,message,wp,lp,SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,3000,&result)!=0;
}

static bool visible(const WCHAR *label)
{
    HWND w=nullptr;
    while ((w=FindWindowExW(window,w,L"Button",label)))
        if (IsWindowVisible(w)) return true;
    return false;
}

static bool updated(const WCHAR *label,bool shown)
{
    ULONGLONG until=GetTickCount64()+6000;
    do {
        if (visible(label)==shown) return send_ui(window,WM_NULL,0,0) && visible(label)==shown;
    } while (GetTickCount64()<until && delay());
    fprintf(stderr,"Expected control visibility %d\n",shown);
    return false;
}

static HANDLE find_library(HANDLE job)
{
    ULONGLONG until=GetTickCount64()+6000;
    do {
        HWND w=nullptr;
        while ((w=FindWindowExW(nullptr,w,WD_LIBRARY,nullptr))) {
            DWORD pid;
            if (!GetWindowThreadProcessId(w,&pid)) continue;
            HANDLE process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|SYNCHRONIZE,FALSE,pid);
            if (!process) continue;
            BOOL ours=FALSE;
            if (IsProcessInJob(process,job,&ours) && ours) {
                window=w;
                return process;
            }
            CloseHandle(process);
        }
    } while (GetTickCount64()<until && delay());
    return nullptr;
}

// A different path per row and a real, small JPEG poster. No original media
// files are required. The background file check will mark them unavailable.
static bool seed(WdStore *db,const WCHAR *dir)
{
    bool ok=false;
    WdImage pixels={};
    WdSource *s=calloc(1,sizeof(*s));
    WdPoster *p=calloc(1,sizeof(*p));
    CHECK(s && p && wd_image_new(&pixels,160,90,RGB(34,103,206)));
    CHECK(SUCCEEDED(wd_poster_write(&pixels,p)));
    CHECK(sqlite3_exec(db,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)==SQLITE_OK);
    s->width=160;
    s->height=90;
    s->kind=WD_PHOTO;
    s->stamp.bytes=1234;
    for (int i=0;i<records;i++) {
        WCHAR name[64];
        swprintf(name,WD_LEN(name),L"%ls %05d.png",i%2 ? L"Море" : L"Долина",i);
        CHECK(wd_join(s->path,WD_PATH,dir,name));
        memcpy(s->stamp.id,&i,sizeof(i));
        CHECK(wd_store_add(db,s,p,0)==S_OK);
    }
    CHECK(wd_store_favorite(db,records-1,true)==S_OK);
    CHECK(sqlite3_exec(db,"COMMIT",nullptr,nullptr,nullptr)==SQLITE_OK);
    ok=true;
cleanup:
    free(s);
    free(p);
    wd_image_free(&pixels);
    return ok;
}

static int order(const void *p,const void *q)
{
    int64_t a=*(const int64_t *)p,b=*(const int64_t *)q;
    return (a>b)-(a<b);
}

static void report(const char *label,int64_t *times)
{
    qsort(times,samples,sizeof(*times),order);
    printf("%s n=%d median=%.2f ms p95=%.2f p99=%.2f worst=%.2f\n",label,samples,
        times[samples/2-1]/1e4,times[samples*95/100-1]/1e4,times[samples*99/100-1]/1e4,times[samples-1]/1e4);
    fflush(stdout);
}

typedef struct {
    HANDLE job,controller,ui;
    HWND view,edit;
    WCHAR dir[WD_PATH];
} Session;

static Session sessions[2];

static bool start(Session *s,const WCHAR *build,int index)
{
    WdStore *db=nullptr;
    WCHAR name[120],exe[WD_PATH];
    WdStatus state={};
    bool ok=false;
    DWORD length=GetFullPathNameW(L".",WD_PATH,s->dir,nullptr);
    CHECK(length && length<WD_PATH && (s->job=wd_job()));
    if (build) {
        length=GetFullPathNameW(build,WD_PATH,exe,nullptr);
        CHECK(length && length<WD_PATH && wd_join(exe,WD_PATH,exe,L"WallpaperDesk.exe"));
    } else CHECK(wd_sibling(exe,L"WallpaperDesk.exe"));
    CHECK(GetFileAttributesW(exe)!=INVALID_FILE_ATTRIBUTES);
    swprintf(name,WD_LEN(name),L"response-%lu-%llu-%d",GetCurrentProcessId(),GetTickCount64(),index);
    CHECK(wd_join(s->dir,WD_PATH,s->dir,name) && CreateDirectoryW(s->dir,nullptr));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",s->dir));
    CHECK(FAILED(wd_call((WdCommand){},nullptr)));
    db=wd_store_open();
    CHECK(db && seed(db,s->dir));
    wd_store_close(db);
    db=nullptr;
    int64_t started=wd_clock();
    CHECK(wd_spawn_path(exe,L"--tray",s->job,nullptr,0,&s->controller));
    ULONGLONG until=GetTickCount64()+6000;
    while (FAILED(wd_call((WdCommand){},&state)))
        CHECK(GetTickCount64()<until && WaitForSingleObject(s->controller,5)==WAIT_TIMEOUT);
    CHECK(state.pid==GetProcessId(s->controller));
    int64_t opened=wd_clock();
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_OPEN},nullptr)));
    int64_t accepted=wd_clock();
    CHECK((s->ui=find_library(s->job)));
    s->view=window;
    // Keep the inspector and the grid visible together at high display scales.
    int dpi=(int)GetDpiForWindow(window);
    CHECK(dpi>0);
    if (dpi!=96) CHECK(SetWindowPos(window,nullptr,0,0,MulDiv(1160,dpi,96),MulDiv(756,dpi,96),
                                   SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE));
    CHECK(updated(L"Море 09999",true));
    if (!build) {
        printf("Window scale %d dpi\n",dpi);
        printf("Catalog %d, controller %.2f ms, open accepted %.2f ms, first title %.2f ms\n",
               records,(opened-started)/1e4,(accepted-opened)/1e4,(wd_clock()-opened)/1e4);
    }
    CHECK(updated(L"Указать файл",true) && visible(L"Добавить в избранное"));
    CHECK((s->edit=FindWindowExW(window,nullptr,L"Edit",nullptr)));
    ok=true;
cleanup:
    wd_store_close(db);
    return ok;
}

static bool finish(Session *s,bool paired)
{
    WCHAR temp[WD_PATH];
    if (!paired) {
        PROCESS_MEMORY_COUNTERS_EX mem={.cb=sizeof(mem)};
        CHECK(GetProcessMemoryInfo(s->ui,(PROCESS_MEMORY_COUNTERS *)&mem,sizeof(mem)));
        printf("Library private %.2f MiB\n",mem.PrivateUsage/1048576.);
    }
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",s->dir));
    CHECK(PostMessageW(s->view,WM_CLOSE,0,0) && WaitForSingleObject(s->ui,6000)==WAIT_OBJECT_0);
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_QUIT},nullptr)));
    CHECK(WaitForSingleObject(s->controller,4000)==WAIT_OBJECT_0);
    CHECK(wd_data(temp,L"library.db") && DeleteFileW(temp) && RemoveDirectoryW(s->dir));
    return true;
cleanup:
    return false;
}

enum Action { SELECT_CARD, SEARCH_DATE, SEARCH_NAME };
static bool measure(enum Action action,int count,int reverse)
{
    const char *names[]={"Select card","Search by date","Search by name"};
    const WCHAR *queries[]={L"ДоЛиНа",L"мОрЕ"};
    const WCHAR *titles[]={action==SEARCH_NAME ? L"Долина 00000" : L"Долина 09998",
                           action==SEARCH_NAME ? L"Море 00001" : L"Море 09999"};
    if (action!=SELECT_CARD) for (int j=0;j<count;j++) {
        window=sessions[j].view;
        if (action==SEARCH_NAME)
            CHECK(send_ui(window,UI_ACTIVATE,UI_ORDER+1,0) && updated(titles[1],true));
        // Prime the UI with a result that cannot contain the next target.
        CHECK(send_ui(sessions[j].edit,WM_SETTEXT,0,(LPARAM)queries[1]) &&
              updated(titles[0],false) && updated(titles[1],true));
    }

    bool paired=count==2;
    int warmup=paired ? 24 : 0;
    int64_t times[samples];
    for (int i=0;i<warmup+(paired ? 600 : samples);i++) {
        // ABBA gives each card and query equal time in first and second place.
        int first=paired ? reverse^((i^(i>>1))&1) : 0;
        int64_t elapsed[2]={};
        ULONG64 used[2]={};
        for (int t=0;t<count;t++) {
            int side=t^first;
            Session *s=&sessions[side];
            window=s->view;
            ULONG64 before=0,after=0;
            if (paired) CHECK(QueryProcessCycleTime(s->ui,&before));
            int64_t start_time=wd_clock();
            if (action==SELECT_CARD) {
                CHECK(send_ui(window,UI_ACTIVATE,UI_TILE+1-i%2,0));
                CHECK(updated(L"Добавить в избранное",i%2!=0));
            } else {
                CHECK(send_ui(s->edit,WM_SETTEXT,0,(LPARAM)queries[i%2]));
                CHECK(updated(titles[i%2],true) && !visible(titles[1-i%2]));
            }
            elapsed[side]=wd_clock()-start_time;
            if (paired) {
                CHECK(QueryProcessCycleTime(s->ui,&after) && after>=before);
                used[side]=after-before;
            }
        }
        if (!paired) times[i]=elapsed[0];
        else if (i>=warmup) printf("%s,%d,%d,%lld,%lld,%llu,%llu\n",names[action],i-warmup,
                first,elapsed[0],elapsed[1],used[0],used[1]);
    }
    if (!paired) report(names[action],times);
    return true;
cleanup:
    return false;
}

int wmain(int argc,WCHAR **argv)
{
    bool reverse=argc==5 && !wcscmp(argv[4],L"--reverse");
    bool paired=(argc==4 || reverse) && !wcscmp(argv[1],L"--pair");
    if (argc!=1 && !paired) {
        fputs("wd_response_test [--pair BUILD_A BUILD_B [--reverse]]\n",stderr);
        return 2;
    }
    int count=paired ? 2 : 1;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 1;
    int result=1;
    timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    if (!timer) timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
    CHECK(timer && SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_OUTPUTS",L"1"));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_UI",L"1"));
    for (int i=0;i<count;i++) {
        int side=i^reverse;
        CHECK(start(&sessions[side],paired ? argv[2+side] : nullptr,side));
    }
    if (paired) puts("Action,Sample,First,A100ns,B100ns,ACycles,BCycles");
    CHECK(measure(SELECT_CARD,count,reverse));
    CHECK(measure(SEARCH_DATE,count,reverse));
    CHECK(measure(SEARCH_NAME,count,reverse));
    for (int i=0;i<count;i++) CHECK(finish(&sessions[i],paired));
    result=0;
cleanup:
    for (int i=0;i<count;i++) {
        if (sessions[i].job) CloseHandle(sessions[i].job);
        if (sessions[i].ui) CloseHandle(sessions[i].ui);
        if (sessions[i].controller) CloseHandle(sessions[i].controller);
    }
    if (timer) CloseHandle(timer);
    CoUninitialize();
    return result;
}
