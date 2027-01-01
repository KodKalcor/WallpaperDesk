#include "library.h"
#include <shlwapi.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>

int ui_list_mode(const WdListInfo *info)
{
    return info->trigger ? WD_ORDER_COUNT+(int)info->trigger-1 : (int)info->mode;
}

const WCHAR *ui_order_name(int mode)
{
    static const WCHAR *names[]={L"По кругу",L"Перемешать",L"Один проход",L"По времени",L"При входе",L"По теме"};
    return (unsigned)mode<WD_LEN(names) ? names[mode] : L"";
}

static void submit(Library *ui,JobType kind,int64_t id,const WdPlaylist *list,bool choose)
{
    if (ui->list_busy) return;
    Task *job=calloc(1,sizeof(*job));
    if (!job || !(job->list=calloc(1,sizeof(*list)))) {
        free(job);
        ui_toast(ui,wd_error(E_OUTOFMEMORY),true);
        return;
    }
    job->type=kind;
    job->enabled=choose;
    job->id=id;
    if (kind==JOB_LIST_RESTORE) job->step=(unsigned)ui->step;
    if (list) *job->list=*list;
    ui->list_busy=wd_submit(&ui->worker,job);
}

void ui_lists_load(Library *ui,int64_t id)
{
    submit(ui,JOB_LIST_OPEN,id,nullptr,false);
}

bool ui_lists_can_replace(Library *ui)
{
    const ScalePanel *p=&ui->scale;
    const WdListInfo *info=&ui->list.info;
    return p->playlist && !ui->list_busy && info->id==p->playlist && info->revision==p->revision &&
        p->step>=0 && p->step<(int)info->count && ui->list.steps[p->step].asset==p->source;
}

bool ui_lists_use_copy(Library *ui)
{
    const ScalePanel *p=&ui->scale;
    if (!p->output || !ui_lists_can_replace(ui)) return false;
    WdItem *copy=wd_find_item(ui,p->output);
    if (!copy || copy->missing || copy->kind!=WD_VIDEO) return false;
    // Keep the original duration, fit, daily time and any other occurrences
    // of the same video. The worker checks the revision again inside SQLite.
    WdPlaylist list=ui->list;
    list.steps[p->step].asset=p->output;
    submit(ui,JOB_LIST_SAVE,list.info.id,&list,false);
    if (!ui->list_busy) return false;
    ui->step=p->step;
    ui->list_reveal=true;
    ui->playlists=true;
    ui->focus=0;
    return true;
}

typedef struct {
    Library *ui;
    WdStep step;
    int64_t choices[257];
    WCHAR name[WD_SET_NAME];
    const WCHAR *caption;
    WdTrigger trigger;
} Editor;

static void place(HWND dialog,Library *ui)
{
    if (ui->testing) SetWindowPos(dialog,HWND_BOTTOM,-31000,-31000,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
}

static INT_PTR CALLBACK name_proc(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    Editor *e=(Editor *)GetWindowLongPtrW(w,DWLP_USER);
    if (msg==WM_INITDIALOG) {
        e=(Editor *)lp;
        SetWindowLongPtrW(w,DWLP_USER,lp);
        place(w,e->ui);
        if (e->caption) SetWindowTextW(w,e->caption);
        SendDlgItemMessageW(w,101,EM_SETLIMITTEXT,WD_SET_NAME-1,0);
        SetDlgItemTextW(w,101,e->name);
        return TRUE;
    }
    if (msg!=WM_COMMAND || !e) return FALSE;
    if (LOWORD(wp)==101 && HIWORD(wp)==EN_CHANGE) {
        EnableWindow(GetDlgItem(w,IDOK),GetWindowTextLengthW(GetDlgItem(w,101))>0);
        return TRUE;
    }
    if (LOWORD(wp)==IDOK || LOWORD(wp)==IDCANCEL) {
        GetDlgItemTextW(w,101,e->name,WD_SET_NAME);
        EndDialog(w,LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

bool ui_ask_name(Library *ui,const WCHAR *title,WCHAR *name)
{
    Editor e={.ui=ui,.caption=title};
    wd_copy(e.name,WD_LEN(e.name),name);
    if (DialogBoxParamW(nullptr,MAKEINTRESOURCEW(240),ui->window,name_proc,(LPARAM)&e)!=IDOK) return false;
    return wd_copy(name,WD_SET_NAME,e.name);
}

static void transfer(Library *ui,bool importing)
{
    if (!importing && !ui->list.info.count) return;
    Task *job=calloc(1,sizeof(*job));
    if (!job || !(job->plan_file=calloc(WD_PATH,sizeof(WCHAR))) ||
        !(job->list=calloc(1,sizeof(*job->list)))) {
        wd_dispose(job);
        ui_toast(ui,wd_error(E_OUTOFMEMORY),true);
        return;
    }
    OPENFILENAMEW dialog={
        .lStructSize=sizeof(dialog),.hwndOwner=ui->window,
        .lpstrFilter=L"Плейлисты WallpaperDesk (*.wdlist)\0*.wdlist\0",
        .lpstrFile=job->plan_file,.nMaxFile=WD_PATH,.lpstrDefExt=L"wdlist",
        .lpstrTitle=importing ? L"Импорт плейлиста" : L"Экспорт в новый файл",
        .Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_HIDEREADONLY|OFN_DONTADDTORECENT
    };
    if (importing) {
        dialog.Flags|=OFN_FILEMUSTEXIST;
        if (!GetOpenFileNameW(&dialog)) goto cancel;
        Editor editor={.ui=ui};
        wcsncpy(editor.name,wd_basename(job->plan_file),WD_SET_NAME-1);
        WCHAR *dot=wcsrchr(editor.name,L'.');
        if (dot && dot!=editor.name) *dot=0;
        if (DialogBoxParamW(nullptr,MAKEINTRESOURCEW(240),ui->window,name_proc,(LPARAM)&editor)!=IDOK)
            goto cancel;
        wd_copy(job->list->info.name,WD_SET_NAME,editor.name);
        job->type=JOB_LIST_IMPORT;
    } else {
        *job->list=ui->list;
        job->type=JOB_LIST_EXPORT;
        wd_copy(job->plan_file,WD_PATH,ui->list.info.name);
        for (WCHAR *p=job->plan_file;*p;p++) if (wcschr(L":*?\"<>|/\\",*p)) *p=L'_';
        wcscat(job->plan_file,L".wdlist");
        if (!GetSaveFileNameW(&dialog)) goto cancel;
    }
    ui->list_busy=wd_submit(&ui->worker,job);
    if (importing) ui_toast(ui,L"Проверяем файлы плейлиста…",false);
    return;
cancel:
    wd_dispose(job);
}

static void filter(HWND w,Editor *e)
{
    WCHAR query[WD_TITLE];
    GetDlgItemTextW(w,101,query,WD_TITLE);
    HWND box=GetDlgItem(w,102);
    SendMessageW(box,WM_SETREDRAW,FALSE,0);
    SendMessageW(box,LB_RESETCONTENT,0,0);
    int selected=0,shown=0;
    for (int i=0;i<e->ui->library.count;i++) {
        const WdItem *v=&e->ui->library.items[i];
        if (v->missing) continue;
        const WCHAR *name=wd_basename(v->path);
        if (query[0] && !StrStrIW(name,query)) continue;
        if (shown>=256 && v->id!=e->step.asset) continue;
        WCHAR label[WD_TITLE+36];
        swprintf(label,WD_LEN(label),L"%ls     ·     #%lld",name,v->id);
        LRESULT n=SendMessageW(box,LB_ADDSTRING,0,(LPARAM)label);
        if (n<0) break;
        e->choices[n]=v->id;
        if (v->id==e->step.asset) selected=(int)n;
        shown++;
    }
    if (shown) SendMessageW(box,LB_SETCURSEL,selected,0);
    EnableWindow(GetDlgItem(w,IDOK),shown!=0);
    SendMessageW(box,WM_SETREDRAW,TRUE,0);
    InvalidateRect(box,nullptr,TRUE);
}

static bool load_step(HWND w,Editor *e)
{
    LRESULT n=SendDlgItemMessageW(w,102,LB_GETCURSEL,0,0);
    if (n<0 || n>=(LRESULT)WD_LEN(e->choices)) return false;
    WdItem *v=wd_find_item(e->ui,e->choices[n]);
    if (!v || v->missing) return false;
    if (e->caption) {
        e->step.asset=v->id;
        e->step.fit=(WdFit)SendDlgItemMessageW(w,103,CB_GETCURSEL,0,0);
        return (unsigned)e->step.fit<WD_FIT_COUNT;
    }
    BOOL ok=FALSE;
    UINT seconds=GetDlgItemInt(w,104,&ok,FALSE);
    WCHAR at[8];
    GetDlgItemTextW(w,105,at,WD_LEN(at));
    if (!ok || seconds>86400 || wcslen(at)!=5 || at[2]!=L':' ||
        wcsspn(at,L"0123456789")!=2 || wcsspn(at+3,L"0123456789")!=2) return false;
    unsigned hour=wcstoul(at,nullptr,10),minute=wcstoul(at+3,nullptr,10);
    if (hour>23 || minute>59) return false;
    e->step=(WdStep){v->id,seconds,hour*60+minute,
                      (WdFit)SendDlgItemMessageW(w,103,CB_GETCURSEL,0,0)};
    return true;
}

static INT_PTR CALLBACK step_proc(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    Editor *e=(Editor *)GetWindowLongPtrW(w,DWLP_USER);
    if (msg==WM_INITDIALOG) {
        e=(Editor *)lp;
        SetWindowLongPtrW(w,DWLP_USER,lp);
        place(w,e->ui);
        SendDlgItemMessageW(w,101,EM_SETLIMITTEXT,WD_TITLE-1,0);
        if (e->trigger) {
            EnableWindow(GetDlgItem(w,104),FALSE);
            EnableWindow(GetDlgItem(w,105),FALSE);
            SetDlgItemTextW(w,106,e->trigger==WD_ON_SIGNIN ?
                L"Следующие обои появятся при новом входе в Windows. Можно перейти вручную." :
                L"Первый шаг для светлой темы Windows, второй для тёмной. Остальные доступны вручную.");
        }
        SendDlgItemMessageW(w,104,EM_SETLIMITTEXT,5,0);
        SendDlgItemMessageW(w,105,EM_SETLIMITTEXT,5,0);
        for (int i=0;i<WD_FIT_COUNT;i++)
            SendDlgItemMessageW(w,103,CB_ADDSTRING,0,(LPARAM)wd_fit_name((WdFit)i));
        SendDlgItemMessageW(w,103,CB_SETCURSEL,e->step.fit,0);
        SetDlgItemInt(w,104,e->step.seconds,FALSE);
        WCHAR time[16];
        swprintf(time,WD_LEN(time),L"%02u:%02u",e->step.minute/60,e->step.minute%60);
        SetDlgItemTextW(w,105,time);
        filter(w,e);
        return TRUE;
    }
    if (msg!=WM_COMMAND || !e) return FALSE;
    switch (LOWORD(wp)) {
    case 101:
        if (HIWORD(wp)==EN_CHANGE) filter(w,e);
        return TRUE;
    case IDCANCEL: EndDialog(w,IDCANCEL); return TRUE;
    case IDOK:
        if (load_step(w,e)) EndDialog(w,IDOK);
        else SetDlgItemTextW(w,106,L"Выберите файл, укажите от 0 до 86 400 секунд и время в формате ЧЧ:ММ.");
        return TRUE;
    }
    return FALSE;
}

bool ui_pick_layout_file(Library *ui,WdAssignment *asset)
{
    Editor e={.ui=ui,.caption=L"Обои для экранов",.step={.asset=asset->id,.fit=asset->fit}};
    if (DialogBoxParamW(nullptr,MAKEINTRESOURCEW(242),ui->window,step_proc,(LPARAM)&e)!=IDOK) return false;
    *asset=(WdAssignment){e.step.asset,e.step.fit,ui->matte};
    return true;
}

static int choose_list(Library *ui)
{
    HMENU menu=CreatePopupMenu();
    if (!menu) return -1;
    for (unsigned i=0;i<ui->lists.count;i++) {
        WdListInfo *item=&ui->lists.items[i];
        WCHAR text[2*WD_SET_NAME+20];
        unsigned n=0;
        for (const WCHAR *p=item->name;*p;p++) {
            if (*p==L'&') text[n++]=L'&';
            text[n++]=*p;
        }
        swprintf(text+n,WD_LEN(text)-n,L"   (%u)",item->count);
        AppendMenuW(menu,MF_STRING|(item->id==ui->list.info.id ? MF_CHECKED : 0),i+1,text);
    }
    if (ui->lists.count) AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,ui->lists.count+1,L"Создать плейлист…");
    const Action *a=wd_action(ui,UI_LIST_CHOOSE);
    POINT pos;
    if (a) {
        pos=(POINT){MulDiv(a->bounds.x,ui->dpi,96),MulDiv(a->bounds.y+a->bounds.h+3,ui->dpi,96)};
        ClientToScreen(ui->window,&pos);
    } else GetCursorPos(&pos);
    int choice=(int)TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,
                                     pos.x,pos.y,ui->window,nullptr);
    DestroyMenu(menu);
    return choice-1;
}

static unsigned suggested_time(const WdPlaylist *list)
{
    bool used[1440]={};
    for (unsigned i=0;i<list->info.count;i++) used[list->steps[i].minute]=true;
    unsigned m=list->info.count ? (list->steps[list->info.count-1].minute+60)%1440 : 480;
    while (used[m]) m=(m+1)%1440;
    return m;
}

static void select_mode(Library *ui,int id)
{
    if (!ui->list.info.id) return;
    if (ui->list_busy) {
        // Keep only the last choice. It must be applied to the revision
        // returned by the worker, never to the previous copy of the list.
        ui->mode_list=ui->list.info.id;
        ui->requested_mode=id;
        return;
    }
    int mode=id-UI_LIST_MODE;
    if (mode==ui_list_mode(&ui->list.info)) return;
    WdPlaylist list=ui->list;
    list.info.mode=mode<WD_ORDER_COUNT ? (WdOrder)mode : WD_LOOP;
    list.info.trigger=mode<WD_ORDER_COUNT ? WD_TIMED : (WdTrigger)(mode-WD_ORDER_COUNT+1);
    submit(ui,JOB_LIST_SAVE,list.info.id,&list,false);
    if (ui->list_busy) {
        ui->mode_list=list.info.id;
        ui->requested_mode=id;
    }
}

static void play_saved(Library *ui,int mode)
{
    WdCommand c=ui->play_after_edit;
    if (c.op!=WD_PLAY_LIST || ui->list_busy) return;
    ui->play_after_edit=(WdCommand){};
    if (!ui->list.info.count || c.asset.id!=ui->list.info.id) return;
    if (mode && mode!=UI_LIST_MODE+ui_list_mode(&ui->list.info)) return;
    ui_request(ui,JOB_COMMAND,c);
}

void ui_lists_received(Library *ui,Task *job)
{
    int mode=ui->requested_mode;
    int64_t target=ui->mode_list;
    ui->requested_mode=0;
    ui->mode_list=0;
    ui->list_busy=false;
    if (job->type==JOB_LIST_EXPORT) {
        const WCHAR *text=job->result==HRESULT_FROM_WIN32(ERROR_FILE_EXISTS) ?
            L"Такой файл уже есть. Выберите другое имя." :
            FAILED(job->result) ? wd_error(job->result) : L"Плейлист сохранён в файл";
        ui_toast(ui,text,FAILED(job->result));
        if (mode && ui->list.info.id==target) select_mode(ui,mode);
        play_saved(ui,mode);
        return;
    }
    if (FAILED(job->result)) {
        ui->play_after_edit=(WdCommand){};
        const WCHAR *text=wd_error(job->result);
        if (job->type==JOB_LIST_RESTORE) {
            if (job->result==WD_E_MOVED) text=L"Исходное видео изменено или недоступно. Копия осталась в шаге.";
            if (job->result==WD_E_BUSY) text=L"Исходное видео занято. Повторите попытку позже.";
            if (job->result==WD_E_STALE || job->result==WD_E_MOVED) ui_catalog(ui,ui->selected);
        }
        ui_toast(ui,text,true);
        ui->add_media=0;
        if (job->result==WD_E_STALE && job->type!=JOB_LIST_OPEN) ui_lists_load(ui,ui->list.info.id);
        return;
    }
    bool changed=ui->list.info.id!=job->list->info.id;
    wd_lists_free(&ui->lists);
    ui->lists=job->lists;
    job->lists=(WdLists){};
    ui->list=*job->list;
    if (job->type==JOB_LIST_IMPORT) {
        ui_catalog(ui,ui->selected);
        ui_toast(ui,L"Плейлист и его файлы добавлены в библиотеку",false);
    }
    if (changed) ui->list_scroll=ui->step=0;
    if (ui->step>=(int)ui->list.info.count) ui->step=ui->list.info.count ? (int)ui->list.info.count-1 : 0;
    if (job->type==JOB_LIST_SAVE || job->type==JOB_LIST_RESTORE) ui->list_reveal=true;
    if (job->type==JOB_LIST_RESTORE) ui_toast(ui,L"В шаге снова используется исходное видео",false);
    if (mode && ui->list.info.id==target) select_mode(ui,mode);
    play_saved(ui,mode);
    if (ui->add_media && ui->playlists) {
        if (job->enabled) ui_lists_action(ui,UI_LIST_CHOOSE);
        else ui_lists_action(ui,ui->list.info.id ? UI_LIST_ADD : UI_LIST_NEW);
    } else ui->add_media=0;
}

void ui_lists_action(Library *ui,int id)
{
    if (id==UI_PLAYLISTS || id==UI_LIST_FROM_FILE) {
        ui->layouts=ui->settings=ui->details=false;
        ui->playlists=true;
        ui->focus=0;
        ui->add_media=id==UI_LIST_FROM_FILE ? ui->selected : 0;
        WdScreen *s=wd_screen(ui);
        int64_t selected=ui->list.info.id ? ui->list.info.id : s ? s->playlist : 0;
        if (!ui->list_busy) submit(ui,JOB_LIST_OPEN,selected,nullptr,ui->add_media!=0);
        return;
    }
    if (!ui->playlists) return;
    if (id==UI_LIST_PLAY && ui->list.info.count) { ui_command(ui,WD_PLAY_LIST); return; }
    if (id==UI_LIST_STOP) { ui_command(ui,WD_STOP_LIST); return; }
    if (id==UI_LIST_PREV) { ui_command(ui,WD_PREVIOUS); return; }
    if (id==UI_LIST_IMPORT || id==UI_LIST_EXPORT) {
        if (ui->list_busy) return;
        transfer(ui,id==UI_LIST_IMPORT);
        return;
    }
    WdPlaylist list=ui->list;
    WdListInfo *info=&list.info;
    int pos=ui->step;
    if (!info->id && id!=UI_LIST_NEW && id!=UI_LIST_CHOOSE) return;
    bool valid=pos>=0 && pos<(int)info->count;
    Editor editor={.ui=ui,.trigger=info->trigger};
    if (id==UI_LIST_EVENTS) {
        HMENU options=CreatePopupMenu();
        if (!options) return;
        for (int i=WD_DAILY;i<WD_ORDER_COUNT+WD_TRIGGER_COUNT-1;i++)
            AppendMenuW(options,MF_STRING|(ui_list_mode(info)==i ? MF_CHECKED : 0),UI_LIST_MODE+i,ui_order_name(i));
        const Action *a=wd_action(ui,id);
        POINT popup;
        if (a) {
            popup=(POINT){MulDiv(a->bounds.x,ui->dpi,96),MulDiv(a->bounds.y+a->bounds.h+3,ui->dpi,96)};
            ClientToScreen(ui->window,&popup);
        } else GetCursorPos(&popup);
        id=TrackPopupMenuEx(options,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,popup.x,popup.y,ui->window,nullptr);
        DestroyMenu(options);
        if (!id) return;
    }
    if (id>=UI_LIST_MODE && id<UI_LIST_MODE+WD_ORDER_COUNT+WD_TRIGGER_COUNT-1) {
        select_mode(ui,id);
        return;
    }
    if (ui->list_busy) return;
    if (id>=UI_STEP && id<UI_STEP+(int)info->count) {
        ui->step=id-UI_STEP;
        ui->list_reveal=true;
        return;
    }
    switch (id) {
    case UI_LIST_RESTORE: {
        WdItem *v=valid ? wd_find_item(ui,list.steps[pos].asset) : nullptr;
        if (v && v->kind==WD_VIDEO && v->original>0 && !ui->scale.visible)
            submit(ui,JOB_LIST_RESTORE,v->original,&list,false);
        return;
    }
    case UI_LIST_CHOOSE: {
        int n=choose_list(ui);
        if (n<0) ui->add_media=0;
        else if (n==(int)ui->lists.count) ui_lists_action(ui,UI_LIST_NEW);
        else if (n<(int)ui->lists.count) ui_lists_load(ui,ui->lists.items[n].id);
        return;
    }
    case UI_LIST_NEW:
    case UI_LIST_RENAME:
        if (id==UI_LIST_NEW) {
            list=(WdPlaylist){};
            swprintf(editor.name,WD_SET_NAME,L"Плейлист %u",ui->lists.count+1);
        } else wd_copy(editor.name,WD_SET_NAME,info->name);
        if (DialogBoxParamW(nullptr,MAKEINTRESOURCEW(240),ui->window,name_proc,(LPARAM)&editor)!=IDOK) {
            ui->add_media=0;
            return;
        }
        wd_copy(info->name,WD_SET_NAME,editor.name);
        break;
    case UI_LIST_DELETE:
        if (MessageBoxW(ui->window,L"Удалить этот плейлист? Файлы останутся в библиотеке.",
                        info->name,MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)==IDYES)
            submit(ui,JOB_LIST_DELETE,info->id,&list,false);
        return;
    case UI_LIST_ADD:
    case UI_LIST_EDIT:
        if (!ui->library.count) {
            ui->add_media=0;
            ui_activate(ui,UI_ADD);
            return;
        }
        if (id==UI_LIST_ADD) {
            if (info->count==WD_STEPS) {
                ui->add_media=0;
                ui_toast(ui,L"В плейлисте уже 512 шагов.",true);
                return;
            }
            pos=(int)info->count;
            editor.step=(WdStep){ui->add_media ? ui->add_media : ui->selected,0,suggested_time(&list),ui->fit};
        } else if (valid) editor.step=list.steps[pos];
        else return;
        ui->add_media=0;
        if (DialogBoxParamW(nullptr,MAKEINTRESOURCEW(241),ui->window,step_proc,(LPARAM)&editor)!=IDOK) return;
        if (id==UI_LIST_ADD) info->count++;
        list.steps[pos]=editor.step;
        ui->step=pos;
        break;
    case UI_LIST_UP:
    case UI_LIST_DOWN: {
        int other=pos+(id==UI_LIST_UP ? -1 : 1);
        if (!valid || other<0 || other>=(int)info->count) return;
        WdStep tmp=list.steps[pos];
        list.steps[pos]=list.steps[other];
        list.steps[other]=tmp;
        ui->step=other;
        break;
    }
    case UI_LIST_REMOVE:
        if (!valid) return;
        memmove(&list.steps[pos],&list.steps[pos+1],(info->count-pos-1)*sizeof(WdStep));
        info->count--;
        break;
    default: return;
    }
    submit(ui,JOB_LIST_SAVE,info->id,&list,false);
}
