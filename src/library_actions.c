#include "library.h"
#include "com.h"
#include <commdlg.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <stdio.h>
#include <stdlib.h>

enum { MENU_UNLOAD=990, MENU_QUIT, MENU_RESCAN, MENU_SAFE, MENU_WINDOWS, MENU_EXAMPLES, MENU_REPORT };

bool ui_theme(Library *ui,bool toggle)
{
    WCHAR *path=malloc(WD_PATH*sizeof(WCHAR));
    if (!path || !wd_data(path,L"library.ini")) { free(path); return false; }
    if (!toggle) ui->colors.dark=GetPrivateProfileIntW(L"View",L"Dark",0,path)!=0;
    else {
        ui->colors.dark=!ui->colors.dark;
        WritePrivateProfileStringW(L"View",L"Dark",ui->colors.dark ? L"1" : L"0",path);
    }
    free(path);
    wd_palette(ui);
    if (ui->edit_brush) DeleteObject(ui->edit_brush);
    unsigned bg=ui->colors.panel;
    ui->edit_brush=CreateSolidBrush(RGB(bg>>16,bg>>8,bg));
    BOOL dark=ui->colors.dark;
    DwmSetWindowAttribute(ui->window,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
    ui_redraw(ui);
    return true;
}

static void free_paths(WCHAR **paths,int n)
{
    for (int i=0;i<n;i++) free(paths[i]);
    free(paths);
}

void ui_batch(Library *ui,WCHAR **paths,int count,int64_t link)
{
    if (!count || ui->batch || !(ui->batch=wd_import(ui->window,ui->worker.job,paths,count,link))) {
        free_paths(paths,count);
        ui_toast(ui,ui->batch ? L"Дождитесь завершения импорта" : L"Нет доступных файлов",true);
    }
    ui_redraw(ui);
}

static void select_media(Library *ui,int64_t link)
{
    IFileOpenDialog *dialog=nullptr;
    IShellItemArray *items=nullptr;
    HRESULT hr;
    DWORD options,n=0;
    const COMDLG_FILTERSPEC filters[]={
        {L"Фото и видео",WD_PHOTO_PATTERNS L";" WD_VIDEO_PATTERNS},
        {L"Фото",WD_PHOTO_PATTERNS},{L"Видео",WD_VIDEO_PATTERNS}
    };
    WD_TRY(CoCreateInstance(&CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,
                            &IID_IFileOpenDialog,(void **)&dialog));
    WD_TRY(IFileOpenDialog_GetOptions(dialog,&options));
    options|=FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_DONTADDTORECENT|FOS_NOCHANGEDIR;
    if (!link) options|=FOS_ALLOWMULTISELECT;
    WD_TRY(IFileOpenDialog_SetOptions(dialog,options));
    WD_TRY(IFileOpenDialog_SetFileTypes(dialog,WD_LEN(filters),filters));
    WD_TRY(IFileOpenDialog_SetTitle(dialog,link ? L"Указать новое расположение" : L"Добавить в библиотеку"));
    WD_TRY(IFileOpenDialog_Show(dialog,ui->window));
    WD_TRY(IFileOpenDialog_GetResults(dialog,&items));
    WD_TRY(IShellItemArray_GetCount(items,&n));
    WD_REQUIRE(n && n<=10000,E_INVALIDARG);
    WCHAR **paths=calloc(n,sizeof(WCHAR *));
    WD_REQUIRE(paths,E_OUTOFMEMORY);
    int used=0;
    for (DWORD i=0;i<n;i++) {
        IShellItem *file=nullptr;
        PWSTR path=nullptr;
        if (SUCCEEDED(IShellItemArray_GetItemAt(items,i,&file)) &&
            SUCCEEDED(IShellItem_GetDisplayName(file,SIGDN_FILESYSPATH,&path))) {
            paths[used]=_wcsdup(path);
            if (paths[used]) used++;
        }
        CoTaskMemFree(path);
        WD_RELEASE_COM(file);
    }
    ui_batch(ui,paths,used,link);
cleanup:
    WD_RELEASE_COM(items);
    WD_RELEASE_COM(dialog);
    if (FAILED(hr) && hr!=HRESULT_FROM_WIN32(ERROR_CANCELLED)) ui_toast(ui,wd_error(hr),true);
}

void ui_drag(Library *ui,HDROP drop)
{
    UINT n=DragQueryFileW(drop,0xffffffff,nullptr,0);
    WCHAR **paths=n && n<=10000 ? calloc(n,sizeof(*paths)) : nullptr;
    int count=0;
    if (paths) for (UINT i=0;i<n;i++) {
        UINT len=DragQueryFileW(drop,i,nullptr,0);
        if (!len || len>=WD_PATH) continue;
        WCHAR *path=calloc(len+1,sizeof(WCHAR));
        if (path && DragQueryFileW(drop,i,path,len+1)==len) paths[count++]=path;
        else free(path);
    }
    DragFinish(drop);
    ui_batch(ui,paths,count,0);
}

static void examples(Library *ui)
{
    WCHAR *dir=calloc(WD_PATH,sizeof(WCHAR)), *pattern=calloc(WD_PATH,sizeof(WCHAR));
    WCHAR **paths=calloc(64,sizeof(*paths));
    int count=0;
    if (dir && pattern && paths && wd_sibling(dir,L"examples") && wd_join(pattern,WD_PATH,dir,L"*")) {
        WIN32_FIND_DATAW entry;
        HANDLE search=FindFirstFileW(pattern,&entry);
        if (search!=INVALID_HANDLE_VALUE) {
            do {
                WdKind kind;
                if (!(entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) && wd_file_kind(entry.cFileName,&kind) &&
                    wd_join(pattern,WD_PATH,dir,entry.cFileName)) {
                    paths[count]=_wcsdup(pattern);
                    if (paths[count]) count++;
                }
            } while (count<64 && FindNextFileW(search,&entry));
            FindClose(search);
        }
    }
    free(dir);
    free(pattern);
    if (!count) {
        free(paths);
        ui_toast(ui,L"Распакуйте папку examples рядом с WallpaperDesk.exe",true);
    } else ui_batch(ui,paths,count,0);
}

static void show_file(Library *ui,WdItem *item)
{
    PIDLIST_ABSOLUTE pidl=nullptr;
    HRESULT hr=SHParseDisplayName(item->path,nullptr,&pidl,0,nullptr);
    if (SUCCEEDED(hr)) hr=SHOpenFolderAndSelectItems(pidl,0,nullptr,0);
    CoTaskMemFree(pidl);
    if (FAILED(hr)) ui_toast(ui,wd_error(WD_E_MOVED),true);
}

// The one-shot system wallpaper command passes the original file to
// Explorer. Other formats may rely on optional codecs in our own process.
static bool system_photo(const WdItem *v)
{
    if (!v || v->kind!=WD_PHOTO || v->missing) return false;
    const WCHAR *label=wd_file_label(v->path);
    return !wcscmp(label,L"JPEG") || !wcscmp(label,L"PNG");
}

static void keep_in_windows(Library *ui,WdItem *v)
{
    if (!system_photo(v) || GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)) return;
    if (ui->batch) { ui_toast(ui,wd_error(WD_E_BUSY),true); return; }
    WdSource *source=calloc(1,sizeof(*source));
    if (!source) return;
    source->id=v->id;
    source->stamp=v->stamp;
    source->kind=v->kind;
    wd_copy(source->path,WD_PATH,v->path);
    WCHAR prompt[WD_TITLE+380],title[WD_TITLE];
    swprintf(prompt,WD_LEN(prompt),
        L"Установить «%ls» как обычный фон Windows на всех экранах?\n\n"
        L"Это заменит текущий системный фон или слайд-шоу. WallpaperDesk выключит автозапуск "
        L"и полностью закроется. Библиотека сохранится.\n\n"
        L"Повторный запуск приложения вернёт ваши назначения поверх нового фона.",
        wd_title(v,title));
    int answer=MessageBoxW(ui->window,prompt,L"Оставить картинку Windows и выйти",
                           MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION);
    if (answer!=IDYES) { free(source); return; }
    static const DESKTOP_WALLPAPER_POSITION positions[]={DWPOS_FILL,DWPOS_FIT,DWPOS_STRETCH,DWPOS_CENTER};
    IDesktopWallpaper *desktop=nullptr;
    HANDLE file=INVALID_HANDLE_VALUE;
    HRESULT hr=wd_source_file(source,&file);
    bool startup=wd_autostart_enabled();
    if (SUCCEEDED(hr)) hr=CoCreateInstance(&CLSID_DesktopWallpaper,nullptr,CLSCTX_ALL,
                                           &IID_IDesktopWallpaper,(void **)&desktop);
    if (SUCCEEDED(hr) && startup && !wd_autostart(false)) hr=WD_E_STORE;
    if (SUCCEEDED(hr)) {
        DESKTOP_WALLPAPER_POSITION previous;
        COLORREF previous_color;
        hr=IDesktopWallpaper_GetPosition(desktop,&previous);
        if (SUCCEEDED(hr)) hr=IDesktopWallpaper_GetBackgroundColor(desktop,&previous_color);
        if (SUCCEEDED(hr)) {
            hr=IDesktopWallpaper_SetPosition(desktop,positions[ui->fit]);
            if (SUCCEEDED(hr) && (ui->fit==WD_CONTAIN || ui->fit==WD_CENTER))
                hr=IDesktopWallpaper_SetBackgroundColor(desktop,ui->matte);
            if (SUCCEEDED(hr)) hr=IDesktopWallpaper_SetWallpaper(desktop,nullptr,source->path);
            if (FAILED(hr)) {
                IDesktopWallpaper_SetPosition(desktop,previous);
                IDesktopWallpaper_SetBackgroundColor(desktop,previous_color);
            }
        }
        if (FAILED(hr) && startup) wd_autostart(true);
    }
    WD_RELEASE_COM(desktop);
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    free(source);
    if (SUCCEEDED(hr)) ui_command(ui,WD_QUIT);
    else ui_toast(ui,wd_error(hr),true);
}

static void report(Library *ui)
{
    WCHAR path[MAX_PATH]=L"WallpaperDesk-report.txt";
    OPENFILENAMEW dialog={.lStructSize=sizeof(dialog),.hwndOwner=ui->window,
        .lpstrFilter=L"Текстовый отчёт\0*.txt\0\0",.lpstrFile=path,.nMaxFile=WD_LEN(path),.lpstrDefExt=L"txt",
        .lpstrTitle=L"Сохранить обезличенный отчёт под новым именем",
        .Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_PATHMUSTEXIST};
    if (!GetSaveFileNameW(&dialog)) return;
    if (!wcsrchr(path,L'.') || _wcsicmp(wcsrchr(path,L'.'),L".txt")) {
        ui_toast(ui,L"Выберите текстовый файл с расширением .txt",true);
        return;
    }
    HANDLE file=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file==INVALID_HANDLE_VALUE) {
        ui_toast(ui,L"Не удалось сохранить отчёт. Выберите новое имя файла.",true);
        return;
    }
    const WdStatus *s=&ui->status;
    char data[4096];
    int n=snprintf(data,sizeof(data),"WallpaperDesk " WD_VERSION " " WD_ARCH "\r\n"
        "mode=%d safe=%d displays=%d battery=%d locked=%d\r\n"
        "preset=%d fps=%d pause_covered=%d pause_battery=%d gpu=%d sound=%d volume=%u speaker=%u\r\n",
        s->manual,s->safe,s->total,s->battery,s->locked,s->prefs.preset,wd_limit(s->prefs),
        s->prefs.pause_covered,s->prefs.pause_battery,s->prefs.gpu,s->prefs.sound,s->prefs.volume,s->prefs.speaker+1);
    for (int i=0;i<s->count;i++) {
        const WdScreen *a=&s->screen[i];
        n+=snprintf(data+n,sizeof(data)-(size_t)n,
            "screen=%d size=%dx%d active=%d reason=%d error=0x%08lX covered=%d "
            "frames=%lld requests=%lld first_us=%lld vendor=%u device=%u playlist_step=%u/%u audio=%d audio_error=0x%08lX\r\n",i+1,a->bounds.w,a->bounds.h,
            a->pid!=0,a->reason,(DWORD)a->error,a->covered,a->frames,a->requests,a->first_us,a->vendor,a->device,
            a->position,a->steps,a->sound,(DWORD)a->sound_error);
    }
    DWORD written=0;
    bool ok=WriteFile(file,data,(DWORD)n,&written,nullptr) && written==(DWORD)n;
    CloseHandle(file);
    ui_toast(ui,ok ? L"Отчёт сохранён без путей и имён файлов" : L"Ошибка записи отчёта",!ok);
}

static LRESULT CALLBACK number_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(window,&ps);
        RECT r;
        GetClientRect(window,&r);
        SetDCBrushColor(dc,RGB(23,43,78));
        FillRect(dc,&r,GetStockObject(DC_BRUSH));
        WCHAR name[16];
        GetWindowTextW(window,name,WD_LEN(name));
        HFONT font=CreateFontW(-90,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,
                               CLEARTYPE_QUALITY,0,L"Segoe UI");
        HFONT before=SelectObject(dc,font);
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,RGB(255,255,255));
        DrawTextW(dc,name,-1,&r,DT_SINGLELINE|DT_CENTER|DT_VCENTER);
        SelectObject(dc,before);
        DeleteObject(font);
        EndPaint(window,&ps);
        return 0;
    }
    if (msg==WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(window,msg,wp,lp);
}

void ui_numbers_end(Library *ui)
{
    for (int i=0;i<WD_MAX_OUTPUTS;i++) if (ui->numbers[i]) {
        DestroyWindow(ui->numbers[i]);
        ui->numbers[i]=nullptr;
    }
    KillTimer(ui->window,UI_NUMBERS);
}

static void identify(Library *ui)
{
    ui_numbers_end(ui);
    WNDCLASSW cls={.lpfnWndProc=number_proc,.hInstance=GetModuleHandleW(nullptr),
                   .lpszClassName=L"WallpaperDesk.Number"};
    RegisterClassW(&cls);
    for (int i=0;i<ui->status.count;i++) {
        WdRect r=ui->status.screen[i].bounds;
        WCHAR number[16];
        swprintf(number,WD_LEN(number),L"%d",i+1);
        ui->numbers[i]=CreateWindowExW(WS_EX_TRANSPARENT|WS_EX_LAYERED|WS_EX_TOOLWINDOW|
            WS_EX_TOPMOST|WS_EX_NOACTIVATE,cls.lpszClassName,number,WS_POPUP,r.x+(r.w-180)/2,
            r.y+(r.h-130)/2,180,130,nullptr,nullptr,cls.hInstance,nullptr);
        if (ui->numbers[i]) {
            SetLayeredWindowAttributes(ui->numbers[i],0,230,LWA_ALPHA);
            ShowWindow(ui->numbers[i],SW_SHOWNOACTIVATE);
        }
    }
    SetTimer(ui->window,UI_NUMBERS,2200,nullptr);
}

void ui_end_preview(Library *ui)
{
    if (!ui->preview) return;
    HWND preview=ui->preview;
    ui->preview=nullptr;
    wd_child_close(&ui->player,false);
    DestroyWindow(preview);
    EnableWindow(ui->window,TRUE);
    SetActiveWindow(ui->window);
}

static LRESULT CALLBACK preview_proc(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    Library *ui=(Library *)GetWindowLongPtrW(w,GWLP_USERDATA);
    if (msg==WM_NCCREATE) {
        SetWindowLongPtrW(w,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW *)lp)->lpCreateParams);
        return TRUE;
    }
    if (msg==WM_ERASEBKGND) return TRUE;
    if (msg==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(w,&ps);
        RECT r;
        GetClientRect(w,&r);
        FillRect(dc,&r,GetStockObject(BLACK_BRUSH));
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,RGB(225,229,242));
        HFONT old=SelectObject(dc,ui->edit_font);
        DrawTextW(dc,L"Подготовка предпросмотра…",-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        SelectObject(dc,old);
        EndPaint(w,&ps);
        return 0;
    }
    if (ui && (msg==WM_CLOSE || msg==WM_LBUTTONUP || (msg==WM_KEYDOWN && wp==VK_ESCAPE))) {
        ui_end_preview(ui);
        return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}

static void preview(Library *ui,WdItem *item)
{
    WdScreen *s=wd_screen(ui);
    if (!s || item->missing || ui->preview) return;
    if (item->kind==WD_VIDEO && (ui->status.manual!=WD_AUTO || ui->status.safe ||
         ui->status.locked || (ui->status.battery && ui->status.prefs.pause_battery))) {
        ui_toast(ui,L"Предпросмотр видео приостановлен. Проверьте режим воспроизведения.",true);
        return;
    }
    WNDCLASSW wc={.lpfnWndProc=preview_proc,.hInstance=GetModuleHandleW(nullptr),
        .hCursor=LoadCursorW(nullptr,IDC_ARROW),.lpszClassName=L"WallpaperDesk.Preview"};
    RegisterClassW(&wc);
    MONITORINFO m={.cbSize=sizeof(m)};
    GetMonitorInfoW(MonitorFromWindow(ui->window,MONITOR_DEFAULTTONEAREST),&m);
    WdRect frame=wd_rect(m.rcWork);
    WdRect r=wd_fit(s->bounds.w,s->bounds.h,frame.w*4/5,frame.h*4/5,WD_CONTAIN).target;
    DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN;
    RECT outer={0,0,r.w,r.h};
    AdjustWindowRectExForDpi(&outer,style,FALSE,WS_EX_DLGMODALFRAME,ui->dpi);
    WdRect box=wd_rect(outer);
    ui->preview=CreateWindowExW(WS_EX_DLGMODALFRAME,wc.lpszClassName,L"Предпросмотр   ·   Esc, чтобы закрыть",
        style,frame.x+(frame.w-box.w)/2,frame.y+(frame.h-box.h)/2,box.w,box.h,
        ui->window,nullptr,wc.hInstance,ui);
    if (!ui->preview) return;
    RECT client;
    GetClientRect(ui->preview,&client);
    WdSource *source=calloc(1,sizeof(*source));
    HRESULT hr=E_OUTOFMEMORY;
    if (source) {
        source->id=item->id;
        source->kind=item->kind;
        source->stamp=item->stamp;
        wd_copy(source->path,WD_PATH,item->path);
        hr=wd_child_open(&ui->player,ui->worker.job,source,(WdLaunch){
            .mode=WD_MODE_PREVIEW,.parent=ui->preview,.bounds=wd_rect(client),.fit=ui->fit,
            .matte=ui->matte,.fps=wd_limit(ui->status.prefs),.gpu=ui->status.prefs.gpu});
        free(source);
    }
    if (FAILED(hr)) {
        ui_end_preview(ui);
        ui_toast(ui,wd_error(hr),true);
        return;
    }
    EnableWindow(ui->window,FALSE);
    ShowWindow(ui->preview,SW_SHOW);
}

void ui_preview_event(Library *ui)
{
    if (!ui->preview || !ui->player.shared) return;
    WdChannel *ch=ui->player.shared;
    if (ch->state==WD_FAILED || WaitForSingleObject(ui->player.process,0)==WAIT_OBJECT_0 ||
        (ch->state==WD_LOADING && GetTickCount64()-ui->player.started>WD_READY_MS)) {
        HRESULT hr=FAILED(ch->result) ? ch->result : WD_E_MEDIA;
        ui_end_preview(ui);
        ui_toast(ui,wd_error(hr),true);
    } else if (ch->state==WD_PREPARED) wd_child_control(&ui->player,WD_SHOW,wd_limit(ui->status.prefs));
}

static void selected_option(HMENU menu,int id,const WCHAR *label,bool checked)
{
    AppendMenuW(menu,MF_STRING|(checked ? MF_CHECKED : 0),id,label);
}

static const unsigned delays[]={1,5,15,30,60,120,300,600,1800,3600,0};
static_assert(UI_UNLOAD_DELAY+WD_LEN(delays)<=UI_PLAYLISTS);
static const unsigned fades[]={0,500,1000,2000,3000,5000,8000,10000};
static_assert(UI_FADE_MS+WD_LEN(fades)<=UI_FADE_LAST);

void ui_fade_text(WCHAR *text,size_t cap,unsigned ms)
{
    if (!ms) wd_copy(text,cap,L"Без перехода");
    else if (ms%1000) swprintf(text,cap,L"%u мс",ms);
    else swprintf(text,cap,L"%u с",ms/1000);
}

void ui_delay_text(WCHAR *text,size_t cap,unsigned seconds)
{
    if (!seconds) wd_copy(text,cap,L"Не выгружать");
    else if (!(seconds%60)) swprintf(text,cap,L"Через %u мин",seconds/60);
    else swprintf(text,cap,L"Через %u с",seconds);
}

void ui_menu(Library *ui,int id)
{
    HMENU menu=CreatePopupMenu();
    if (!menu) return;
    WdItem *v=wd_selected(ui);
    switch (id) {
    case UI_FADE: {
        WCHAR text[32];
        for (int i=0;i<(int)WD_LEN(fades);i++) {
            ui_fade_text(text,WD_LEN(text),fades[i]);
            selected_option(menu,UI_FADE_MS+i,text,fades[i]==ui->status.prefs.fade_ms);
        }
        break;
    }
    case UI_UNLOAD_AFTER: {
        WCHAR text[32];
        bool listed=false;
        for (int i=0;i<(int)WD_LEN(delays);i++) {
            bool selected=delays[i]==ui->status.prefs.unload_seconds;
            listed|=selected;
            ui_delay_text(text,WD_LEN(text),delays[i]);
            selected_option(menu,UI_UNLOAD_DELAY+i,text,selected);
        }
        if (!listed) {
            ui_delay_text(text,WD_LEN(text),ui->status.prefs.unload_seconds);
            AppendMenuW(menu,MF_STRING|MF_CHECKED|MF_DISABLED,0,text);
        }
        break;
    }
    case UI_VOLUME:
        for (int i=0;i<=10;i++) {
            WCHAR text[18];
            swprintf(text,WD_LEN(text),L"%d %%",i*10);
            selected_option(menu,UI_VOLUME_LEVEL+i,text,ui->status.prefs.volume==(unsigned)i*10);
        }
        break;
    case UI_SPEAKER:
        for (int i=0;i<ui->status.count;i++) {
            WCHAR text[160];
            swprintf(text,WD_LEN(text),L"Экран %d   ·   %ls",i+1,ui->status.screen[i].label);
            selected_option(menu,UI_SPEAKER_ID+i,text,ui->status.prefs.speaker==(unsigned)i);
        }
        break;
    case UI_SCREEN:
        for (int i=0;i<ui->status.count;i++) {
            WCHAR text[128];
            WdScreen *s=&ui->status.screen[i];
            swprintf(text,WD_LEN(text),L"Экран %d   ·   %d × %d%ls%ls%ls",i+1,s->bounds.w,s->bounds.h,
                     s->primary ? L"   ·   Основной" : L"",s->layout!=WD_SINGLE ? L"   ·   " : L"",
                     s->layout!=WD_SINGLE ? ui_layout_name(s->layout) : L"");
            selected_option(menu,UI_TARGET+i,text,ui->index==i);
        }
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,UI_LAYOUTS,L"Раскладки экранов\tCtrl+M");
        AppendMenuW(menu,MF_STRING,UI_IDENTIFY,L"Определить экраны");
        break;
    case UI_MODE:
        for (int i=0;i<WD_FIT_COUNT;i++)
            selected_option(menu,UI_FIT+i,wd_fit_name((WdFit)i),i==(int)ui->fit);
        break;
    case UI_SORT:
        selected_option(menu,UI_ORDER,L"Сначала новые",ui->order==0);
        selected_option(menu,UI_ORDER+1,L"По названию",ui->order==1);
        selected_option(menu,UI_ORDER+2,L"Сначала старые",ui->order==2);
        break;
    case UI_ACCESS:
        selected_option(menu,UI_AVAILABLE,L"Все файлы",ui->access==0);
        selected_option(menu,UI_AVAILABLE+1,L"Доступные",ui->access==1);
        selected_option(menu,UI_AVAILABLE+2,L"Недоступные",ui->access==2);
        break;
    case UI_MORE:
        if (!v) break;
        AppendMenuW(menu,MF_STRING,UI_PREVIEW,L"Предпросмотр\tПробел");
        if (v->kind==WD_VIDEO && !v->missing)
            AppendMenuW(menu,MF_STRING,UI_SCALE,L"Апскейл видео…\tCtrl+U");
        AppendMenuW(menu,MF_STRING,UI_FAVORITE,v->favorite ? L"Убрать из избранного\tF" : L"В избранное\tF");
        AppendMenuW(menu,MF_STRING,UI_LAYOUTS,L"Выбрать экраны…\tCtrl+M");
        AppendMenuW(menu,MF_STRING,UI_LIST_FROM_FILE,L"Добавить в плейлист…");
        AppendMenuW(menu,MF_STRING,UI_OPEN_FOLDER,L"Показать в проводнике");
        AppendMenuW(menu,MF_STRING,UI_RELINK,L"Указать другой файл…");
        if (system_photo(v))
            AppendMenuW(menu,MF_STRING,MENU_WINDOWS,L"Оставить картинку Windows и выйти…");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,UI_DELETE,L"Удалить из библиотеки\tDel");
        break;
    default:
        AppendMenuW(menu,MF_STRING,UI_SOUND,ui->status.prefs.sound ? L"Выключить звук" : L"Включить звук");
        AppendMenuW(menu,MF_STRING,UI_RESUME,L"Вернуть авторежим");
        AppendMenuW(menu,MF_STRING,MENU_UNLOAD,L"Выгрузить из памяти");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,UI_LAYOUTS,L"Раскладки экранов\tCtrl+M");
        AppendMenuW(menu,MF_STRING,UI_RULES,L"Правила приложений…\tCtrl+R");
        AppendMenuW(menu,MF_STRING,UI_KEYS,L"Горячие клавиши…\tCtrl+K");
        AppendMenuW(menu,MF_STRING,MENU_RESCAN,L"Обновить библиотеку\tF5");
        AppendMenuW(menu,MF_STRING,MENU_EXAMPLES,L"Добавить примеры");
        if (ui->scale.source) AppendMenuW(menu,MF_STRING,UI_SCALE_PROGRESS,L"Апскейл видео…");
        AppendMenuW(menu,MF_STRING,MENU_REPORT,L"Сохранить отчёт…");
        AppendMenuW(menu,MF_STRING,UI_UPDATES,L"Обновления");
        AppendMenuW(menu,MF_STRING,UI_INFO,L"О программе\tF1");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,MENU_QUIT,L"Выйти из WallpaperDesk");
        break;
    }
    const Action *a=wd_action(ui,id);
    POINT pos;
    if (a) {
        pos=(POINT){MulDiv(a->bounds.x,ui->dpi,96),MulDiv(a->bounds.y+a->bounds.h+3,ui->dpi,96)};
        ClientToScreen(ui->window,&pos);
    } else GetCursorPos(&pos);
    int command=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,pos.x,pos.y,ui->window,nullptr);
    DestroyMenu(menu);
    if (command) ui_activate(ui,command);
}

void ui_command(Library *ui,WdOperation op)
{
    WdCommand c={.op=op,.index=ui->index,.topology=ui->status.topology};
    if (op==WD_PLAY_LIST) c.asset.id=ui->list.info.id;
    if (op==WD_SET) c.asset=(WdAssignment){ui->selected,ui->fit,ui->matte};
    ui_request(ui,JOB_COMMAND,c);
}

void ui_set_volume(Library *ui,int volume)
{
    WdSettings options=ui->status.prefs;
    if (volume<0 || volume>100 || options.volume==(unsigned)volume) return;
    options.volume=(unsigned)volume;
    ui_request(ui,JOB_COMMAND,(WdCommand){.op=WD_PREFS,.prefs=options});
    ui_redraw(ui);
}

static void set_prefs(Library *ui,int id)
{
    WdSettings options=ui->status.prefs;
    if (id>=UI_FADE_MS && id<UI_FADE_MS+(int)WD_LEN(fades))
        options.fade_ms=fades[id-UI_FADE_MS];
    if (id>=UI_UNLOAD_DELAY && id<UI_UNLOAD_DELAY+(int)WD_LEN(delays))
        options.unload_seconds=delays[id-UI_UNLOAD_DELAY];
    if (id==UI_SOUND) options.sound=!options.sound;
    if (id>=UI_SPEAKER_ID && id<UI_SPEAKER_ID+ui->status.count)
        options.speaker=(unsigned)(id-UI_SPEAKER_ID);
    if (id==UI_COVERED) options.pause_covered=!options.pause_covered;
    if (id==UI_SYNC_HIDDEN) options.sync_hidden=!options.sync_hidden;
    if (id==UI_BATTERY) options.pause_battery=!options.pause_battery;
    if (id==UI_AUTOSTART) options.autostart=!options.autostart;
    if (id>=UI_PRESET && id<UI_PRESET+4) {
        WdPreset preset=(WdPreset)(id-UI_PRESET);
        if (preset!=WD_CUSTOM) {
            WdSettings defaults=wd_defaults();
            options.fps=defaults.fps;
            options.pause_covered=defaults.pause_covered;
            options.pause_battery=defaults.pause_battery;
        }
        options.preset=preset;
    }
    if (id>=UI_GPU && id<UI_GPU+3) options.gpu=(WdGpuMode)(id-UI_GPU);
    if (id>=UI_FPS && id<UI_FPS+4) {
        static const int fps[]={15,24,30,60};
        options.fps=fps[id-UI_FPS];
        if (options.preset==WD_ECO) options.preset=WD_CUSTOM;
    }
    if (id==UI_COVERED || id==UI_BATTERY) options.preset=WD_CUSTOM;
    ui_request(ui,JOB_COMMAND,(WdCommand){.op=WD_PREFS,.prefs=options});
}

static void favorite(Library *ui,WdItem *item)
{
    if (!item) return;
    Task *job=calloc(1,sizeof(*job));
    if (!job) return;
    item->favorite=!item->favorite;
    *job=(Task){.type=JOB_FAVORITE,.id=item->id,.enabled=item->favorite};
    wd_submit(&ui->worker,job);
    if (ui->favorites) wd_sort(ui);
}

static void remove_item(Library *ui,WdItem *v)
{
    if (!v) return;
    WCHAR text[WD_TITLE+128],title[WD_TITLE];
    swprintf(text,WD_LEN(text),L"Убрать «%ls» из библиотеки?\n\nФайл останется на диске.",wd_title(v,title));
    int64_t id=v->id;
    if (MessageBoxW(ui->window,text,WD_ID,MB_ICONQUESTION|MB_OKCANCEL|MB_DEFBUTTON2)==IDOK) {
        Task *job=calloc(1,sizeof(*job));
        if (!job) return;
        *job=(Task){.type=JOB_DELETE,.id=id};
        wd_submit(&ui->worker,job);
    }
}

static void key_help(Library *ui)
{
    TASKDIALOGCONFIG dialog={.cbSize=sizeof(dialog),.hwndParent=ui->window,
        .hInstance=GetModuleHandleW(nullptr),.pszWindowTitle=WD_ID,
        .dwFlags=TDF_POSITION_RELATIVE_TO_WINDOW,.dwCommonButtons=TDCBF_CLOSE_BUTTON,
        .pszMainInstruction=L"Клавиши управления",.pszMainIcon=MAKEINTRESOURCEW(101),
        .pszContent=L"Ctrl+O    Добавить файлы\nCtrl+F    Поиск\nCtrl+L    Плейлисты\nCtrl+M    Экраны\n"
            L"Ctrl+R    Правила приложений\nCtrl+K    Горячие клавиши\nПробел    Предпросмотр\n"
            L"Ctrl+U    Апскейл видео\nCtrl+Shift+U    Вернуть исходник в шаг\n"
            L"Enter    Применить обои\nF    Избранное\nDel    Убрать из библиотеки\n"
            L"Ctrl+P    Общая пауза\nF1    О программе\nF5    Обновить текущий раздел\n\n"
            L"Закрытие окна оставляет значок в трее.\nДля завершения выберите «Выйти из WallpaperDesk»."};
    TaskDialogIndirect(&dialog,nullptr,nullptr,nullptr);
}

static void web_link(Library *ui,const WCHAR *url)
{
    if ((INT_PTR)ShellExecuteW(ui->window,L"open",url,nullptr,nullptr,SW_SHOW)<=32)
        ui_toast(ui,L"Не удалось открыть ссылку в браузере.",true);
}

static void confirm_update(Library *ui,bool install)
{
    WdUpgradeView v=ui->status.update;
    if (v.state!=(install ? WD_UP_READY : WD_UP_OFFER)) return;
    if (install && (ui->batch || ui->writing_prefs || ui->list_busy || ui->layout_busy || ui->preview ||
                    ui->scale.thread)) {
        ui_toast(ui,L"Завершите текущую операцию перед установкой.",true);
        return;
    }
    WCHAR question[512];
    swprintf(question,WD_LEN(question),L"%ls WallpaperDesk %hs?\n\nWindows " WD_WIDEN(WD_ARCH)
             L"   ·   %ls   ·   %.1f МБ\n\n%ls",install ? L"Установить" : L"Скачать",
             v.version,v.portable ? L"ZIP" : L"MSI",v.size/1048576.,
             install ? L"Пакет проверен. Программа закроется и запустится снова. Плейлисты и настройки сохранятся." :
             L"Файл будет загружен из релиза на GitHub. Перед установкой потребуется отдельное подтверждение.");
    if (MessageBoxW(ui->window,question,L"Обновление WallpaperDesk",
                    MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES &&
        ui->status.update.state==v.state && ui->status.update.size==v.size &&
        !strcmp(v.version,ui->status.update.version))
        ui_command(ui,install ? WD_INSTALL_UPDATE : WD_DOWNLOAD_UPDATE);
}

void ui_activate(Library *ui,int id)
{
    WdItem *v=wd_selected(ui);
    bool filter=false;
    if (id==UI_LIBRARY || id==UI_PLAYLISTS || id==UI_PREFS || id==UI_LAYOUTS || id==UI_INFO ||
        id==UI_UPDATES || id==UI_GENERAL || id==UI_LIST_FROM_FILE) ui_scale_leave(ui);
    if ((id>=UI_SCALE && id<=UI_SCALE_COMPARE) || id==UI_SCALE_SAVE_AS ||
        (id>=UI_SCALE_SPLIT && id<UI_SCALE_FRAME_END) ||
        (id>=UI_SCALE_SIZE && id<UI_SCALE_DETAIL+WD_DETAIL_COUNT)) ui_scale_action(ui,id);
    else if (id>=UI_UPDATE_MODE && id<UI_UPDATE_MODE+WD_UPDATE_COUNT) {
        ui->update_choice=(WdUpdateMode)(id-UI_UPDATE_MODE);
        ui->update_edit=ui->update_choice!=ui->status.prefs.updates;
    } else if (id>=UI_LAYOUTS && id<UI_LAYOUT_END) ui_layouts_action(ui,id);
    else if (id>=UI_PLAYLISTS && id<UI_STEP_END) ui_lists_action(ui,id);
    else if (id>=UI_STAR) {
        int i=id-UI_STAR;
        if (i<ui->count) favorite(ui,ui->visible[i]);
    } else if (id>=UI_TILE) {
        wd_choose(ui,id-UI_TILE);
        if (ui->compact) ui->details=true;
    } else if (id>=UI_TARGET && id<UI_TARGET+ui->status.count) {
        ui->index=id-UI_TARGET;
        WdScreen *s=wd_screen(ui);
        WdItem *a=wd_find_item(ui,s->asset.id);
        if (a) {
            ui->selected=a->id;
            wd_sort(ui);
            wd_choose(ui,ui->active);
            ui_show_active(ui);
        } else wd_choose(ui,ui->active);
    } else if (id>=UI_FIT && id<UI_FIT+WD_FIT_COUNT) ui->fit=(WdFit)(id-UI_FIT);
    else if (id>=UI_ORDER && id<UI_ORDER+3) { ui->order=id-UI_ORDER; filter=true; }
    else if (id>=UI_AVAILABLE && id<UI_AVAILABLE+3) { ui->access=id-UI_AVAILABLE; filter=true; }
    else if (id>=UI_VOLUME_LEVEL && id<=UI_VOLUME_LEVEL+10) ui_set_volume(ui,(id-UI_VOLUME_LEVEL)*10);
    else if (id>=UI_SPEAKER_ID && id<UI_SPEAKER_ID+ui->status.count) set_prefs(ui,id);
    else if (id>=UI_UNLOAD_DELAY && id<UI_UNLOAD_DELAY+(int)WD_LEN(delays)) set_prefs(ui,id);
    else if (id>=UI_FADE_MS && id<UI_FADE_MS+(int)WD_LEN(fades)) set_prefs(ui,id);
    else if ((id>=UI_PRESET && id<UI_PRESET+4) || (id>=UI_FPS && id<UI_FPS+4) ||
             (id>=UI_GPU && id<UI_GPU+3)) set_prefs(ui,id);
    else switch (id) {
    case UI_LIBRARY: ui->layouts=ui->playlists=ui->settings=false; ui->details=false; break;
    case UI_PREFS:
    case UI_GENERAL:
    case UI_LINK_UPDATES:
    case UI_UPDATES:
    case UI_INFO:
        ui->layouts=ui->playlists=ui->details=false;
        ui->settings=true;
        ui->settings_page=id==UI_PREFS ? UI_GENERAL : id==UI_LINK_UPDATES ? UI_UPDATES : id;
        ui->settings_scroll=0;
        ui->update_edit=false;
        break;
    case UI_BACK: ui->details=false; break;
    case UI_SEARCH:
        ShowWindow(ui->edit,SW_SHOW);
        SetFocus(ui->edit);
        SendMessageW(ui->edit,EM_SETSEL,0,-1);
        break;
    case UI_CLEAR_SEARCH: SetWindowTextW(ui->edit,L""); break;
    case UI_PICK:
    case UI_ADD: select_media(ui,0); break;
    case UI_RELINK:
        if (v) select_media(ui,v->id);
        break;
    case UI_DELETE: remove_item(ui,v); break;
    case UI_FAVORITE: favorite(ui,v); break;
    case UI_OPEN_FOLDER:
        if (v) show_file(ui,v);
        break;
    case UI_EXAMPLES:
    case MENU_EXAMPLES: examples(ui); break;
    case UI_STOP_IMPORT: if (ui->batch) SetEvent(ui->batch->stop); break;
    case UI_REPORT:
    case MENU_REPORT: report(ui); break;
    case UI_RESET: ui_reset(ui); break;
    case UI_ALL:
    case UI_PHOTOS:
    case UI_VIDEOS: ui->kind=id-UI_ALL; filter=true; break;
    case UI_FAV_ONLY: ui->favorites=!ui->favorites; filter=true; break;
    case UI_FADE:
    case UI_UNLOAD_AFTER:
    case UI_VOLUME:
    case UI_SPEAKER:
    case UI_MODE:
    case UI_SCREEN:
    case UI_SORT:
    case UI_MORE:
    case UI_ACCESS:
    case UI_MENU: ui_menu(ui,id); break;
    case UI_IDENTIFY: identify(ui); break;
    case UI_PREVIEW: if (v) preview(ui,v); break;
    case UI_MATTE: {
        CHOOSECOLORW dialog={.lStructSize=sizeof(dialog),.hwndOwner=ui->window,.rgbResult=ui->matte,
                             .lpCustColors=ui->custom,.Flags=CC_RGBINIT|CC_FULLOPEN};
        if (ChooseColorW(&dialog)) ui->matte=dialog.rgbResult;
        break;
    }
    case UI_APPLY:
        if (v && !v->missing) ui_command(ui,WD_SET);
        else if (v) select_media(ui,v->id);
        break;
    case UI_CANCEL: ui_command(ui,WD_CANCEL); break;
    case UI_CLEAR: ui_command(ui,WD_CLEAR); break;
    case UI_NEXT: ui_command(ui,WD_NEXT); break;
    case UI_PAUSE:
    case UI_RESUME:
    case MENU_UNLOAD: {
        bool resume=ui->status.manual!=WD_AUTO || ui->status.safe || id==UI_RESUME;
        WdManual mode=id==MENU_UNLOAD ? WD_UNLOAD : resume ? WD_AUTO : WD_PAUSE;
        ui_request(ui,JOB_COMMAND,(WdCommand){.op=WD_GLOBAL,.manual=mode});
        break;
    }
    case UI_RULES: case UI_KEYS: ui_controls(ui,id==UI_KEYS); break;
    case UI_THEME: ui_theme(ui,true); break;
    case UI_SOUND:
    case UI_SYNC_HIDDEN:
    case UI_COVERED:
    case UI_BATTERY:
    case UI_AUTOSTART: set_prefs(ui,id); break;
    case MENU_RESCAN: ui_catalog(ui,ui->selected); break;
    case MENU_WINDOWS: keep_in_windows(ui,v); break;
    case MENU_QUIT: if (ui_scale_confirm_close(ui)) { ui_scale_close(ui); ui_command(ui,WD_QUIT); } break;
    case UI_MINIMIZE: ShowWindow(ui->window,SW_MINIMIZE); break;
    case UI_MAXIMIZE: ShowWindow(ui->window,IsZoomed(ui->window) ? SW_RESTORE : SW_MAXIMIZE); break;
    case UI_CLOSE: PostMessageW(ui->window,WM_CLOSE,0,0); break;
    case UI_KEY_HELP: key_help(ui); break;
    case UI_AUTHOR: web_link(ui,L"https://github.com/KodKalcor"); break;
    case UI_PUBLISHER: web_link(ui,L"https://varneth.ru/"); break;
    case UI_PROJECT: web_link(ui,L"https://github.com/KodKalcor/WallpaperDesk"); break;
    case UI_LICENSE: web_link(ui,L"https://github.com/KodKalcor/WallpaperDesk/blob/main/LICENSE"); break;
    case UI_HISTORY: web_link(ui,WD_WIDEN(WD_RELEASES_URL)); break;
    case UI_UPDATE_RESET: ui->update_edit=false; break;
    case UI_UPDATE_SAVE: {
        if (!ui->update_edit) break;
        WdSettings options=ui->status.prefs;
        options.updates=ui->update_choice;
        ui_request(ui,JOB_COMMAND,(WdCommand){.op=WD_PREFS,.prefs=options});
        ui->update_edit=false;
        break;
    }
    case UI_CHECK_UPDATE:
        if (ui->status.update.state!=WD_UP_CHECKING && ui->status.update.state!=WD_UP_LOADING &&
            ui->status.update.state!=WD_UP_INSTALLING && ui->status.update.state!=WD_UP_READY)
            ui_command(ui,WD_CHECK_UPDATES);
        break;
    case UI_DOWNLOAD: confirm_update(ui,false); break;
    case UI_INSTALL: confirm_update(ui,true); break;
    case UI_LATER: ui_command(ui,WD_LATER_UPDATE); break;
    }
    if (filter) { ui->scroll=0; wd_sort(ui); }
    ui_redraw(ui);
}
