#include "library.h"
#include <stdio.h>
#include <psapi.h>
#include <commctrl.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"Line %d: %s (%lu)\n",__LINE__,#test,GetLastError()); goto cleanup; } } while (0)
static HWND window;
static HWND button(const WCHAR *name)
{
    HWND w=nullptr;
    while ((w=FindWindowExW(window,w,L"Button",name)))
        if (IsWindowVisible(w)) return w;
    return nullptr;
}

static HWND wait_button(const WCHAR *name)
{
    for (int i=0;i<200;i++) {
        HWND w=button(name);
        if (w) return w;
        Sleep(15);
    }
    return nullptr;
}

static bool invoke(const WCHAR *name)
{
    HWND w=wait_button(name);
    if (!w) {
        WCHAR label[150];
        while ((w=FindWindowExW(window,w,L"Button",nullptr))) {
            if (IsWindowVisible(w)) {
                GetWindowTextW(w,label,WD_LEN(label));
                char line[512];
                WideCharToMultiByte(CP_UTF8,0,label,-1,line,sizeof(line),nullptr,nullptr);
                fprintf(stderr,"%s ",line);
            }
        }
        fputc('\n',stderr);
        return false;
    }
    DWORD_PTR result;
    return SendMessageTimeoutW(w,BM_CLICK,0,0,SMTO_ABORTIFHUNG,1800,&result)!=0;
}

static bool trigger(const WCHAR *name)
{
    HWND w=wait_button(name);
    return w && PostMessageW(w,BM_CLICK,0,0);
}

static HWND modal(const WCHAR *name)
{
    for (int i=0;i<200;i++) {
        HWND w=nullptr;
        while ((w=FindWindowExW(nullptr,w,L"#32770",name)))
            if (GetWindow(w,GW_OWNER)==window && IsWindowVisible(w)) return w;
        Sleep(10);
    }
    return nullptr;
}

static bool ready(HWND w,int rows)
{
    for (int i=0;i<300;i++) {
        if (IsWindowEnabled(GetDlgItem(w,110)) && SendDlgItemMessageW(w,100,LB_GETCOUNT,0,0)==rows) return true;
        Sleep(15);
    }
    fprintf(stderr,"Dialog did not load %d rows\n",rows);
    return false;
}

static bool status(WdStatus *s,int id,int fps,int mode)
{
    uint64_t deadline=GetTickCount64()+6000;
    do {
        if (SUCCEEDED(wd_call((WdCommand){},s)) && s->screen[0].asset.id==id && s->prefs.fps==fps &&
            (int)s->manual==mode && !s->screen[0].pending) return true;
        Sleep(20);
    } while (GetTickCount64()<deadline);
    fprintf(stderr,"State %lld pending %lld mode %d fps %d error %08lx\n",s->screen[0].asset.id,
            s->screen[0].pending,s->manual,s->prefs.fps,(DWORD)s->screen[0].error);
    return false;
}

static bool policy(WdUpdateMode value)
{
    WdStatus snapshot;
    for (int i=0;i<200;i++) {
        if (SUCCEEDED(wd_call((WdCommand){},&snapshot)) && snapshot.prefs.updates==value &&
            snapshot.update.state==WD_UP_IDLE) return true;
        Sleep(15);
    }
    return false;
}

static bool layout(WdStatus *s,int64_t file,WdLayout mode,unsigned mask)
{
    uint64_t deadline=GetTickCount64()+7000;
    do {
        if (SUCCEEDED(wd_call((WdCommand){},s)) && !s->switching && s->count==3) {
            WdScreen *a=&s->screen[0];
            bool ok=true;
            for (int i=0;i<3;i++) if (mask&(1u<<i)) {
                WdScreen *b=&s->screen[i];
                if (b->asset.id!=file || b->layout!=mode || b->members!=mask || !b->pid ||
                    b->pid!=a->pid || b->pending || b->error!=S_OK) ok=false;
            }
            if (ok) return true;
        }
        Sleep(15);
    } while (GetTickCount64()<deadline);
    fprintf(stderr,"Layout %u group %u switching %u error %08lx\n",s->screen[0].layout,
            s->screen[0].members,s->switching,(DWORD)s->screen[0].error);
    return false;
}

static double cpu(HANDLE p)
{
    FILETIME a,b,user,kernel;
    GetProcessTimes(p,&a,&b,&user,&kernel);
    return ((((uint64_t)user.dwHighDateTime<<32)|user.dwLowDateTime)+
            (((uint64_t)kernel.dwHighDateTime<<32)|kernel.dwLowDateTime))/1e4;
}

static bool attach_library(HANDLE job,HANDLE *ui)
{
    window=nullptr;
    uint64_t deadline=GetTickCount64()+6000;
    while (GetTickCount64()<deadline) {
        HWND w=nullptr;
        while ((w=FindWindowExW(nullptr,w,WD_LIBRARY,nullptr))) {
            DWORD pid;
            if (!GetWindowThreadProcessId(w,&pid)) continue;
            HANDLE candidate=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|SYNCHRONIZE,FALSE,pid);
            BOOL ours=FALSE;
            if (candidate && IsProcessInJob(candidate,job,&ours) && ours) {
                *ui=candidate;
                window=w;
                return true;
            }
            if (candidate) CloseHandle(candidate);
        }
        Sleep(10);
    }
    return false;
}

static bool reopen(HANDLE job,HANDLE *controller,HANDLE *ui)
{
    WdStatus state={};
    if (!PostMessageW(window,WM_CLOSE,0,0) || WaitForSingleObject(*ui,3000)!=WAIT_OBJECT_0 ||
        FAILED(wd_call((WdCommand){.op=WD_QUIT},nullptr)) ||
        WaitForSingleObject(*controller,3000)!=WAIT_OBJECT_0) return false;
    CloseHandle(*ui);
    CloseHandle(*controller);
    *ui=*controller=nullptr;
    return wd_spawn(L"WallpaperDesk.exe",L"--tray",job,nullptr,0,controller) &&
        status(&state,0,30,WD_AUTO) && state.pid==GetProcessId(*controller) &&
        SUCCEEDED(wd_call((WdCommand){.op=WD_OPEN},nullptr)) && attach_library(job,ui);
}

// The shell dialog can take focus, so run this optional test on a separate
// desktop. It is never switched to the input desktop.
static int dialog_desktop(const WCHAR *movie)
{
    WCHAR name[96],path[WD_PATH],args[WD_PATH];
    swprintf(name,WD_LEN(name),L"WdSaveAs-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    DWORD length=GetModuleFileNameW(nullptr,path,WD_LEN(path));
    if (!length || length>=WD_LEN(path) || wcschr(movie,L'"') ||
        swprintf(args,WD_LEN(args),L"gui --private %ls \"%ls\"",name,movie)<=0) return 1;
    HDESK desk=CreateDesktopW(name,nullptr,nullptr,0,DESKTOP_CREATEWINDOW|DESKTOP_READOBJECTS|
        DESKTOP_WRITEOBJECTS|DESKTOP_ENUMERATE|DESKTOP_HOOKCONTROL|DESKTOP_CREATEMENU,nullptr);
    if (!desk) return 1;
    DWORD result=1;
    STARTUPINFOW start={.cb=sizeof(start),.lpDesktop=name};
    PROCESS_INFORMATION process={};
    if (CreateProcessW(path,args,nullptr,nullptr,TRUE,0,nullptr,nullptr,&start,&process)) {
        CloseHandle(process.hThread);
        if (WaitForSingleObject(process.hProcess,180000)==WAIT_OBJECT_0)
            GetExitCodeProcess(process.hProcess,&result);
        else TerminateProcess(process.hProcess,1);
        CloseHandle(process.hProcess);
    }
    CloseDesktop(desk);
    return (int)result;
}

static BOOL CALLBACK filename_edit(HWND w,LPARAM data)
{
    WCHAR cls[64],text[WD_TITLE];
    if (GetClassNameW(w,cls,WD_LEN(cls)) && !_wcsicmp(cls,L"Edit") && IsWindowVisible(w) &&
        SendMessageW(w,WM_GETTEXT,WD_LEN(text),(LPARAM)text)>0 &&
        !wcscmp(text,L"Движение · 1280×720 · чётко.mp4")) {
        *(HWND *)data=w;
        return FALSE;
    }
    return TRUE;
}

static bool choose_movie(const WCHAR *action,const WCHAR *path)
{
    if (!trigger(action)) return false;
    HWND dialog=modal(L"Создать новую копию видео"),field=nullptr;
    if (!dialog) return false;
    for (int i=0;i<200 && !field;i++) {
        EnumChildWindows(dialog,filename_edit,(LPARAM)&field);
        if (!field) Sleep(15);
    }
    if (!field) { fputs("Missing suggested output filename\n",stderr); return false; }
    if (path && !SendMessageW(field,WM_SETTEXT,0,(LPARAM)path)) return false;
    if (!PostMessageW(dialog,WM_COMMAND,path ? IDOK : IDCANCEL,0)) return false;
    for (int i=0;i<500 && (IsWindow(dialog) || !IsWindowEnabled(window));i++) Sleep(15);
    return !IsWindow(dialog) && IsWindowEnabled(window);
}

static bool custom_export(const WCHAR *dir,WdStore *db,const WdSource *cached)
{
    bool ok=false;
    WdSource *result=calloc(1,sizeof(*result));
    WCHAR path[WD_PATH],folder[WD_PATH];
    CHECK(result && wd_join(folder,WD_PATH,dir,L"Мои видео") && CreateDirectoryW(folder,nullptr));
    CHECK(wd_join(path,WD_PATH,folder,L"Свежая копия"));
    CHECK(invoke(L"Движение") && invoke(L"Апскейл видео") && invoke(L"720p") && invoke(L"Чётко"));
    CHECK(choose_movie(L"Сохранить как…",nullptr) && wait_button(L"Создать копию"));
    CHECK(FAILED(wd_store_get(db,4,result)));
    CHECK(choose_movie(L"Сохранить как…",cached->path));
    // The modal dialog can disappear just before the library has switched
    // the same button proxies into their running state. Observe both.
    CHECK(wait_button(L"Отменить") && wait_button(L"Создать копию"));
    CHECK(!wd_changed(cached) && FAILED(wd_store_get(db,4,result)));
    CHECK(invoke(L"Создать копию") && wait_button(L"Новая копия…"));
    CHECK(choose_movie(L"Новая копия…",nullptr) && wait_button(L"Открыть в библиотеке"));
    CHECK(choose_movie(L"Новая копия…",path));
    CHECK(wait_button(L"Отменить"));
    CHECK(wd_join(path,WD_PATH,folder,L"Свежая копия.mp4"));
    for (int i=0;i<1000 && !button(L"Открыть в библиотеке");i++) Sleep(25);
    CHECK(invoke(L"Открыть в библиотеке") && wait_button(L"Свежая копия"));
    CHECK(wd_store_get(db,4,result)==S_OK && !wcscmp(path,result->path) &&
          result->width==1280 && result->height==720 && result->kind==WD_VIDEO);
    WdCatalog catalog={};
    CHECK(wd_store_catalog(db,&catalog)==S_OK);
    bool linked=catalog.count==4 && catalog.items[0].id==4 && catalog.items[0].original==2;
    wd_catalog_free(&catalog);
    CHECK(linked);
    CHECK(!wd_changed(cached) && !wd_changed(result) && DeleteFileW(path) && RemoveDirectoryW(folder));
    CHECK(wd_store_get(db,2,result)==S_OK && !wd_changed(result));
    puts("Save As dialog: suggested name, cancel, collision, cache and fresh MP4 OK");
    ok=true;
cleanup:
    free(result);
    return ok;
}

// Optional 640x360 movie. Exercise the real asynchronous encoder through
// the same button proxies used by keyboard and screen-reader navigation.
static bool scale_movie(const WCHAR *file,const WCHAR *dir,WdStore *db,HANDLE job,bool save_as,
                        HANDLE *controller,HANDLE *ui)
{
    bool ok=false;
    WdSource *src=calloc(1,sizeof(*src)),*out=calloc(1,sizeof(*out));
    WdPoster *poster=calloc(1,sizeof(*poster));
    WdStatus state={};
    CHECK(src && out && poster);
    CHECK(wd_join(src->path,WD_PATH,dir,L"Движение.mp4") && CopyFileW(file,src->path,TRUE));
    CHECK(wd_probe_source(job,src,poster,nullptr)==S_OK && src->width==640 && src->height==360);
    CHECK(wd_store_add(db,src,poster,0)==S_OK && src->id==2);
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_REFRESH},nullptr)));
    CHECK(invoke(L"Движение") && invoke(L"Апскейл видео"));
    CHECK(invoke(L"Сравнить кадр") && invoke(L"Увеличить вдвое") && invoke(L"Вернуть масштаб"));
    const WCHAR *half=L"Исходник 50 %, апскейл 50 %. Стрелки меняют границу, Enter возвращает в центр.";
    const WCHAR *right=L"Исходник 75 %, апскейл 25 %. Стрелки меняют границу, Enter возвращает в центр.";
    HWND split=wait_button(half);
    RECT view;
    CHECK(split && GetWindowRect(split,&view));
    MapWindowPoints(nullptr,window,(POINT *)&view,2);
    int cy=(view.top+view.bottom)/2;
    LPARAM drag=MAKELPARAM((view.left+view.right*3)/4,cy);
    SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM((view.left+view.right)/2,cy));
    SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,drag);
    SendMessageW(window,WM_LBUTTONUP,0,drag);
    CHECK(wait_button(right));
    CHECK(PostMessageW(window,WM_KEYDOWN,VK_HOME,0));
    CHECK(wait_button(L"Исходник 0 %, апскейл 100 %. Стрелки меняют границу, Enter возвращает в центр."));
    CHECK(PostMessageW(window,WM_KEYDOWN,VK_END,0));
    CHECK(invoke(L"Исходник 100 %, апскейл 0 %. Стрелки меняют границу, Enter возвращает в центр."));
    CHECK(wait_button(half));
    CHECK(invoke(L"15 %") && invoke(L"Мягко") && invoke(L"85 %") && invoke(L"Баланс"));
    CHECK(wait_button(L"50 %") && invoke(L"Готово"));
    CHECK(FAILED(wd_store_get(db,3,out)) && status(&state,0,30,WD_AUTO));
    CHECK(invoke(L"Сравнить кадр") && invoke(L"Назад к апскейлу") && wait_button(L"Создать копию"));
    CHECK(invoke(L"1080p") && invoke(L"Чётко") && invoke(L"Создать копию"));
    CHECK(wait_button(L"Отменить") && !button(L"Баланс") && invoke(L"Назад в библиотеку"));
    CHECK(wait_button(L"Движение") && invoke(L"Апскейл видео"));
    Sleep(180);
    CHECK(invoke(L"Отменить") && wait_button(L"Создать копию"));
    CHECK(FAILED(wd_store_get(db,3,out)) && status(&state,0,30,WD_AUTO));
    CHECK(invoke(L"720p") && invoke(L"Создать копию"));
    for (int i=0;i<500 && !button(L"Открыть в библиотеке");i++) Sleep(30);
    CHECK(status(&state,0,30,WD_AUTO) && invoke(L"Открыть в библиотеке"));
    CHECK(wait_button(L"Движение · 1280×720 · чётко") && wd_store_get(db,3,out)==S_OK);
    CHECK(out->width==1280 && out->height==720 && out->kind==WD_VIDEO);
    CHECK(invoke(L"Применить к экрану 1") && status(&state,3,30,WD_AUTO));
    CHECK(invoke(L"Снять обои с экрана") && status(&state,0,30,WD_AUTO));
    CHECK(invoke(L"Движение") && invoke(L"Апскейл видео") && invoke(L"В 2 раза") &&
          invoke(L"Чётко") && invoke(L"Создать копию") && invoke(L"Открыть в библиотеке"));
    CHECK(FAILED(wd_store_get(db,4,src)));
    WdPlaylist list={};
    CHECK(wd_list_load(db,1,&list)==S_OK && list.info.count==1);
    list.info.count=3;
    list.info.mode=WD_DAILY;
    list.info.trigger=WD_TIMED;
    list.steps[1]=(WdStep){2,47,1050,WD_CONTAIN};
    list.steps[2]=(WdStep){2,15,1130,WD_STRETCH};
    CHECK(wd_list_save(db,&list)==S_OK);
    CHECK(invoke(L"Плейлисты") && invoke(L"Шаг 2. Движение") && invoke(L"Апскейл видео"));
    CHECK(invoke(L"Назад к плейлисту") && invoke(L"Шаг 2. Движение") && invoke(L"Апскейл видео"));
    CHECK(invoke(L"В 2 раза") && invoke(L"Чётко") && invoke(L"Создать копию"));
    CHECK(wait_button(L"Использовать в шаге"));
    CHECK(invoke(L"Сравнить кадр") && wait_button(L"15 %") && invoke(L"Готово"));
    CHECK(wait_button(L"Использовать в шаге"));
    // Simulate an edit from another process between rendering and approval.
    // Its revision must win. Retrying for the new step then preserves it.
    list.steps[1].seconds=53;
    CHECK(wd_list_save(db,&list)==S_OK);
    CHECK(invoke(L"Использовать в шаге") && wait_button(L"Шаг 2. Движение"));
    Sleep(200);
    CHECK(wd_list_load(db,1,&list)==S_OK && list.steps[1].seconds==53 && list.steps[1].asset==2);
    CHECK(invoke(L"Шаг 2. Движение") && invoke(L"Апскейл видео") && invoke(L"В 2 раза") &&
          invoke(L"Чётко") && invoke(L"Создать копию") && invoke(L"Использовать в шаге"));
    CHECK(wait_button(L"Шаг 2. Движение · 1280×720 · чётко") && wd_list_load(db,1,&list)==S_OK);
    CHECK(list.info.count==3 && list.info.mode==WD_DAILY && list.steps[0].asset==1 &&
          list.steps[1].asset==3 && list.steps[1].seconds==53 && list.steps[1].minute==1050 &&
          list.steps[1].fit==WD_CONTAIN && list.steps[2].asset==2 && list.steps[2].fit==WD_STRETCH);
    CHECK(status(&state,0,30,WD_AUTO) && invoke(L"Библиотека"));
    puts("A selected playlist step can use the copy and keeps schedule, duration, fit and newer edits");
    // Both application processes restart. The only persisted association
    // between the two movie IDs is the one written at render time.
    CHECK(reopen(job,controller,ui));
    CHECK(invoke(L"Плейлисты") && invoke(L"Шаг 2. Движение · 1280×720 · чётко") &&
          wait_button(L"Вернуть исходник"));
    // A concurrent edit of a different step makes this view obsolete.
    // Its title becomes a visible barrier for the refreshed revision.
    list.steps[0].asset=3;
    list.steps[1].seconds=37;
    CHECK(wd_list_save(db,&list)==S_OK);
    int64_t revision=list.info.revision;
    CHECK(invoke(L"Вернуть исходник") && wait_button(L"Шаг 1. Движение · 1280×720 · чётко"));
    CHECK(wd_list_load(db,1,&list)==S_OK && list.info.revision==revision && list.steps[1].asset==3);
    RECT old;
    CHECK(GetWindowRect(window,&old));
    UINT flags=SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOZORDER;
    CHECK(SetWindowPos(window,nullptr,0,0,MulDiv(530,(int)GetDpiForWindow(window),96),old.bottom-old.top,flags));
    CHECK(invoke(L"Шаг 2. Движение · 1280×720 · чётко") && invoke(L"Вернуть исходник"));
    CHECK(wait_button(L"Шаг 2. Движение") && wait_button(L"Апскейл видео"));
    CHECK(wd_list_load(db,1,&list)==S_OK && list.info.revision==revision+1 &&
          list.info.mode==WD_DAILY && list.info.count==3 && list.steps[0].asset==3 &&
          list.steps[1].asset==2 && list.steps[1].seconds==37 && list.steps[1].minute==1050 &&
          list.steps[1].fit==WD_CONTAIN && list.steps[2].asset==2 && list.steps[2].fit==WD_STRETCH);
    CHECK(SetWindowPos(window,nullptr,0,0,old.right-old.left,old.bottom-old.top,flags));
    CHECK(!wd_changed(out) && !wd_changed(src) && !button(L"Вернуть исходник"));
    CHECK(status(&state,0,30,WD_AUTO) && invoke(L"Библиотека"));
    puts("Restart, stale restore refusal, narrow toolbar, original and both unaffected steps OK");
    size_t n=wcslen(dir);
    CHECK(!wcsncmp(out->path,dir,n) && !wcsncmp(out->path+n,L"\\Upscaled\\v1-",13));
    if (save_as) CHECK(custom_export(dir,db,out));
    CHECK(DeleteFileW(out->path));
    WCHAR *end=wcsrchr(out->path,L'\\');
    CHECK(end && end>out->path+n+12);
    *end=0;
    // Both directories must be empty, including after cancellation.
    CHECK(RemoveDirectoryW(out->path));
    CHECK(wd_join(out->path,WD_PATH,dir,L"Upscaled") && RemoveDirectoryW(out->path));
    CHECK(wd_join(src->path,WD_PATH,dir,L"Движение.mp4") && DeleteFileW(src->path));
    puts("Scale panel comparison, navigation, cancellation, cached result and explicit apply OK");
    ok=true;
cleanup:
    free(poster);
    free(src);
    free(out);
    return ok;
}

int wmain(int argc,WCHAR **argv)
{
    if (argc==3 && !wcscmp(argv[1],L"--save-as")) return dialog_desktop(argv[2]);
    bool save_as=argc==4 && !wcscmp(argv[1],L"--private");
    if (save_as) {
        WCHAR actual[96];
        DWORD length;
        if (!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,
                actual,sizeof(actual),&length) || wcsncmp(actual,L"WdSaveAs-",9) || wcscmp(actual,argv[2]))
            return 1;
    }
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 1;
    WCHAR dir[WD_PATH],temp[WD_PATH],name[120];
    int result=1;
    WdStore *db=nullptr;
    WdImage pixels={};
    HANDLE controller=nullptr,ui=nullptr,job=wd_job();
    WdSource *s=calloc(1,sizeof(*s));
    WdPoster *p=calloc(1,sizeof(*p));
    WdStatus snapshot={};
    CHECK(s && p && job && GetFullPathNameW(L".",WD_PATH,dir,nullptr));
    swprintf(name,WD_LEN(name),L"gui-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(wd_join(dir,WD_PATH,dir,name) && CreateDirectoryW(dir,nullptr));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_OUTPUTS",L"3"));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_UI",L"1"));
    CHECK(FAILED(wd_call((WdCommand){},nullptr)));
    db=wd_store_open();
    CHECK(db);
    CHECK(wd_join(s->path,WD_PATH,dir,L"Тихий океан.png"));
    CHECK(wd_image_new(&pixels,160,90,RGB(34,103,206)));
    CHECK(SUCCEEDED(wd_image_save(&pixels,s->path)));
    CHECK(wd_probe_source(job,s,p,nullptr)==S_OK && wd_store_add(db,s,p,0)==S_OK);
    CHECK(wd_spawn(L"WallpaperDesk.exe",L"--tray",job,nullptr,0,&controller));
    CHECK(status(&snapshot,0,30,WD_AUTO) && snapshot.pid==GetProcessId(controller));
    int64_t start=wd_clock();
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_OPEN},nullptr)));
    double accepted=(wd_clock()-start)/1e4;
    // A second launch, pause and resume must all be handled while the first
    // window is starting. The job must contain a single library afterwards.
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_OPEN},nullptr)));
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_GLOBAL,.manual=WD_PAUSE},&snapshot)));
    CHECK(snapshot.manual==WD_PAUSE);
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_GLOBAL,.manual=WD_AUTO},&snapshot)));
    CHECK(snapshot.manual==WD_AUTO);
    CHECK(attach_library(job,&ui) && wait_button(L"Тихий океан"));
    printf("open accepted %.1f ms, open to title %.1f ms\n",accepted,(wd_clock()-start)/1e4);
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION members={};
    CHECK(QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&members,sizeof(members),nullptr));
    CHECK(members.ActiveProcesses==2);
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_OPEN},nullptr)));
    CHECK(invoke(L"Настройки") && invoke(L"24"));
    CHECK(status(&snapshot,0,24,WD_AUTO));
    CHECK(invoke(L"30") && status(&snapshot,0,30,WD_AUTO));
    CHECK(invoke(L"Учитывать время, пока обои скрыты, включено"));
    CHECK(invoke(L"Учитывать время, пока обои скрыты, выключено"));
    CHECK(wait_button(L"Учитывать время, пока обои скрыты, включено"));
    CHECK(wait_button(L"Через 30 с") && snapshot.prefs.unload_seconds==30);
    // Dispatch the same commands as the delay menu without showing a system
    // popup or sending input to the user's desktop.
    SendMessageW(window,UI_ACTIVATE,UI_UNLOAD_DELAY,0);
    CHECK(wait_button(L"Через 1 с") && status(&snapshot,0,30,WD_AUTO) && snapshot.prefs.unload_seconds==1);
    SendMessageW(window,UI_ACTIVATE,UI_UNLOAD_DELAY+10,0);
    CHECK(wait_button(L"Не выгружать") && status(&snapshot,0,30,WD_AUTO) && !snapshot.prefs.unload_seconds);
    SendMessageW(window,UI_ACTIVATE,UI_UNLOAD_DELAY+3,0);
    CHECK(wait_button(L"Через 30 с"));
    SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,-2*WHEEL_DELTA),0);
    CHECK(invoke(L"Звук видеообоев, выключено") && wait_button(L"Звук видеообоев, включено"));
    for (int i=0;i<100 && !snapshot.prefs.sound;i++) {
        Sleep(10);
        CHECK(SUCCEEDED(wd_call((WdCommand){},&snapshot)));
    }
    CHECK(snapshot.prefs.sound && snapshot.prefs.fps==30);
    CHECK(invoke(L"Звук видеообоев, включено") && wait_button(L"Звук видеообоев, выключено"));
    HWND volume=wait_button(L"Громкость, 25 %");
    CHECK(volume);
    RECT bar;
    CHECK(GetWindowRect(volume,&bar));
    MapWindowPoints(nullptr,window,(POINT *)&bar,2);
    LPARAM middle=MAKELPARAM((bar.left+bar.right)/2,(bar.top+bar.bottom)/2);
    SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,middle);
    SendMessageW(window,WM_LBUTTONUP,0,middle);
    CHECK(wait_button(L"Громкость, 50 %"));
    for (int i=0;i<100 && snapshot.prefs.volume!=50;i++) {
        Sleep(10);
        CHECK(SUCCEEDED(wd_call((WdCommand){},&snapshot)));
    }
    CHECK(snapshot.prefs.volume==50 && !snapshot.prefs.sound);
    CHECK(invoke(L"О программе") && wait_button(L"KodKalcor") && wait_button(L"VARNETH INTERACTIVE"));
    CHECK(wait_button(L"MIT") && wait_button(L"KodKalcor / WallpaperDesk"));
    CHECK(invoke(L"Перейти к обновлениям") && wait_button(L"Проверить сейчас") && policy(WD_UPDATE_ASK));
    CHECK(invoke(L"Устанавливать автоматически") && invoke(L"Отмена") && policy(WD_UPDATE_ASK));
    CHECK(invoke(L"Только вручную") && invoke(L"Применить") && policy(WD_UPDATE_MANUAL));
    SendMessageW(window,WD_NOTIFY,4,0);
    CHECK(wait_button(L"Клавиши управления"));
    SendMessageW(window,WD_NOTIFY,3,0);
    CHECK(invoke(L"Спрашивать перед скачиванием и установкой") && invoke(L"Применить"));
    CHECK(policy(WD_UPDATE_ASK) && invoke(L"Основные"));
    CHECK(trigger(L"Правила приложений"));
    HWND rules=modal(L"Правила приложений");
    CHECK(rules && ready(rules,0));
    CHECK(SendMessageW(GetDlgItem(rules,101),WM_SETTEXT,0,(LPARAM)L"C:\\Программы\\Тест.exe"));
    CHECK(SendDlgItemMessageW(rules,103,CB_SETCURSEL,WD_RULE_MUTE,0)==WD_RULE_MUTE);
    SendMessageW(rules,WM_COMMAND,110,0);
    CHECK(ready(rules,1));
    WdBindings configured={};
    CHECK(wd_bindings(db,&configured)==S_OK && configured.count==1 && configured.rules[0].enabled &&
          configured.rules[0].reaction==WD_RULE_MUTE &&
          !wcscmp(configured.rules[0].target,L"C:\\Программы\\Тест.exe"));
    wd_bindings_free(&configured);
    SendMessageW(rules,WM_COMMAND,109,0);
    CHECK(SendMessageW(GetDlgItem(rules,101),WM_SETTEXT,0,(LPARAM)L"Тест.exe"));
    SendMessageW(rules,WM_COMMAND,110,0);
    CHECK(ready(rules,2) && IsWindowEnabled(GetDlgItem(rules,106)));
    SendMessageW(rules,WM_COMMAND,106,0);
    CHECK(ready(rules,2) && !IsWindowEnabled(GetDlgItem(rules,106)));
    CHECK(wd_bindings(db,&configured)==S_OK && configured.count==2 &&
          !wcscmp(configured.rules[0].target,L"Тест.exe"));
    wd_bindings_free(&configured);
    SendMessageW(rules,WM_COMMAND,IDCANCEL,0);
    CHECK(trigger(L"Горячие клавиши"));
    HWND keys=modal(L"Горячие клавиши");
    CHECK(keys && ready(keys,0));
    SendDlgItemMessageW(keys,101,HKM_SETHOTKEY,MAKEWORD('K',HOTKEYF_CONTROL|HOTKEYF_ALT|HOTKEYF_SHIFT),0);
    CHECK(SendDlgItemMessageW(keys,103,CB_SETCURSEL,WD_KEY_NEXT,0)==WD_KEY_NEXT);
    SendMessageW(keys,WM_COMMAND,MAKEWPARAM(103,CBN_SELCHANGE),(LPARAM)GetDlgItem(keys,103));
    CHECK(IsWindowEnabled(GetDlgItem(keys,112)) && !IsWindowEnabled(GetDlgItem(keys,104)));
    CHECK(SendDlgItemMessageW(keys,112,CB_SETCURSEL,1,0)==1);
    SendMessageW(keys,WM_COMMAND,110,0);
    CHECK(ready(keys,1));
    CHECK(wd_bindings(db,&configured)==S_OK && configured.key_count==1 && configured.keys[0].screen==1 &&
          configured.keys[0].action==WD_KEY_NEXT && configured.keys[0].key=='K' &&
          configured.keys[0].mods==(MOD_ALT|MOD_SHIFT|MOD_CONTROL));
    wd_bindings_free(&configured);
    SendMessageW(keys,WM_COMMAND,IDCANCEL,0);
    CHECK(invoke(L"Библиотека") && wait_button(L"Тихий океан"));
    HWND search=GetDlgItem(window,UI_SEARCH);
    CHECK(search && SendMessageW(search,WM_SETTEXT,0,(LPARAM)L"леса"));
    CHECK(wait_button(L"Сбросить фильтры"));
    CHECK(SendMessageW(search,WM_SETTEXT,0,(LPARAM)L"ОКЕАН") && wait_button(L"Тихий океан"));
    CHECK(SendMessageW(search,WM_SETTEXT,0,(LPARAM)L""));
    for (int i=0;i<200 && button(L"Очистить поиск");i++) Sleep(10);
    CHECK(!button(L"Очистить поиск"));
    CHECK(wait_button(L"Тихий океан"));
    CHECK(invoke(L"Применить к экрану 1"));
    CHECK(status(&snapshot,1,30,WD_AUTO));
    CHECK(invoke(L"Пауза") && status(&snapshot,1,30,WD_PAUSE));
    CHECK(invoke(L"Продолжить") && status(&snapshot,1,30,WD_AUTO));
    CHECK(invoke(L"Снять обои с экрана") && status(&snapshot,0,30,WD_AUTO));
    CHECK(invoke(L"Экраны") && invoke(L"Экран 3, выбран") && wait_button(L"Экран 3, не выбран"));
    CHECK(invoke(L"Панорама") && invoke(L"Применить") && layout(&snapshot,1,WD_SPAN,3));
    CHECK(!snapshot.screen[2].asset.id && trigger(L"Сохранить текущую"));
    HWND save=modal(L"Сохранить раскладку");
    CHECK(save && SendMessageW(GetDlgItem(save,101),WM_SETTEXT,0,(LPARAM)L"Вечер дома"));
    CHECK(PostMessageW(save,WM_COMMAND,IDOK,0) && wait_button(L"Вечер дома"));
    CHECK(invoke(L"Выбрать все") && invoke(L"Дублировать") && invoke(L"Применить") &&
          layout(&snapshot,1,WD_DUPLICATE,7));
    CHECK(invoke(L"Восстановить") && layout(&snapshot,1,WD_SPAN,3) && !snapshot.screen[2].asset.id);
    CHECK(invoke(L"Раздельно") && invoke(L"Применить") && layout(&snapshot,1,WD_SINGLE,1));
    CHECK(snapshot.screen[1].pid && snapshot.screen[1].pid!=snapshot.screen[0].pid);
    CHECK(invoke(L"Библиотека") && invoke(L"Снять обои с экрана") && status(&snapshot,0,30,WD_AUTO));
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_CLEAR,.index=1},nullptr)));
    CHECK(invoke(L"Плейлисты") && trigger(L"Создать плейлист"));
    HWND dialog=modal(L"Плейлист");
    CHECK(dialog && SendMessageW(GetDlgItem(dialog,101),WM_SETTEXT,0,(LPARAM)L"Тихая бухта"));
    CHECK(PostMessageW(dialog,WM_COMMAND,IDOK,0));
    CHECK(wait_button(L"Тихая бухта") && trigger(L"Добавить шаг"));
    dialog=modal(L"Шаг плейлиста");
    CHECK(dialog && SendMessageW(GetDlgItem(dialog,101),WM_SETTEXT,0,(LPARAM)L"ОКЕАН"));
    CHECK(SendMessageW(GetDlgItem(dialog,104),WM_SETTEXT,0,(LPARAM)L"30"));
    CHECK(SendMessageW(GetDlgItem(dialog,105),WM_SETTEXT,0,(LPARAM)L"09:10"));
    CHECK(PostMessageW(dialog,WM_COMMAND,IDOK,0));
    CHECK(wait_button(L"Шаг 1. Тихий океан"));
    CHECK(wait_button(L"Переход  ·  5 с"));
    SendMessageW(window,UI_ACTIVATE,UI_FADE_MS,0);
    CHECK(wait_button(L"Без перехода") && status(&snapshot,0,30,WD_AUTO) && !snapshot.prefs.fade_ms);
    SendMessageW(window,UI_ACTIVATE,UI_FADE_MS+1,0);
    CHECK(wait_button(L"Переход  ·  500 мс") && status(&snapshot,0,30,WD_AUTO) && snapshot.prefs.fade_ms==500);
    SendMessageW(window,UI_ACTIVATE,UI_FADE_MS+5,0);
    CHECK(wait_button(L"Переход  ·  5 с"));
    WdLists lists={};
    CHECK(wd_lists(db,&lists)==S_OK && lists.count==1 && lists.items[0].count==1);
    WdPlaylist saved={};
    CHECK(wd_list_load(db,lists.items[0].id,&saved)==S_OK && saved.steps[0].seconds==30 &&
          saved.steps[0].asset==1 && saved.steps[0].minute==550);
    wd_lists_free(&lists);
    CHECK(invoke(L"По теме") && wait_button(L"Шаг 1. Тихий океан"));
    for (int i=0;i<200;i++) {
        CHECK(wd_list_load(db,saved.info.id,&saved)==S_OK);
        if (saved.info.trigger==WD_ON_THEME) break;
        Sleep(10);
    }
    CHECK(saved.info.trigger==WD_ON_THEME);
    CHECK(invoke(L"При входе") && invoke(L"По кругу") && invoke(L"По теме") && invoke(L"При входе"));
    for (int i=0;i<200;i++) {
        CHECK(wd_list_load(db,saved.info.id,&saved)==S_OK);
        if (saved.info.trigger==WD_ON_SIGNIN) break;
        Sleep(10);
    }
    CHECK(saved.info.trigger==WD_ON_SIGNIN);
    CHECK(invoke(L"Запустить показ") && status(&snapshot,1,30,WD_AUTO));
    CHECK(snapshot.screen[0].playlist==saved.info.id && invoke(L"Остановить показ"));
    for (int i=0;i<100 && snapshot.screen[0].playlist;i++) {
        Sleep(10);
        CHECK(SUCCEEDED(wd_call((WdCommand){},&snapshot)));
    }
    CHECK(!snapshot.screen[0].playlist && snapshot.screen[0].asset.id==1);
    CHECK(invoke(L"Экраны") && wait_button(L"Тихая бухта"));
    CHECK(invoke(L"Применить") && layout(&snapshot,1,WD_SPAN,7) && snapshot.screen[1].playlist==saved.info.id);
    CHECK(invoke(L"Библиотека") && wait_button(L"Применить к группе"));
    CHECK(invoke(L"Снять обои с группы") && status(&snapshot,0,30,WD_AUTO));
    CHECK(!snapshot.screen[1].asset.id && !snapshot.screen[2].asset.id);
    if (save_as || argc==2) CHECK(scale_movie(argv[argc-1],dir,db,job,save_as,&controller,&ui));
    Sleep(200);
    double start_cpu=cpu(ui);
    Sleep(800);
    PROCESS_MEMORY_COUNTERS_EX mem={.cb=sizeof(mem)};
    GetProcessMemoryInfo(ui,(PROCESS_MEMORY_COUNTERS *)&mem,sizeof(mem));
    printf("library idle %.1f ms CPU/800 ms, private %.1f MiB\n",cpu(ui)-start_cpu,mem.PrivateUsage/1048576.);
    CHECK(PostMessageW(window,WM_CLOSE,0,0) && WaitForSingleObject(ui,2500)==WAIT_OBJECT_0);
    CHECK(status(&snapshot,0,30,WD_AUTO));
    CHECK(SUCCEEDED(wd_call((WdCommand){.op=WD_QUIT},nullptr)));
    CHECK(WaitForSingleObject(controller,3000)==WAIT_OBJECT_0);
    wd_store_close(db);
    db=nullptr;
    CHECK(wd_data(temp,L"library.db") && DeleteFileW(temp) && DeleteFileW(s->path));
    CHECK(RemoveDirectoryW(dir));
    puts("Window controls, Cyrillic search, apply, pause, clean close and tray lifetime OK");
    result=0;
cleanup:
    if (job) CloseHandle(job);
    if (ui) CloseHandle(ui);
    if (controller) CloseHandle(controller);
    wd_store_close(db);
    wd_image_free(&pixels);
    free(s);
    free(p);
    CoUninitialize();
    return result;
}
