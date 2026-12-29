#include "library.h"
#include <commctrl.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>

enum { CTL_LIST=100, CTL_INPUT, CTL_BROWSE, CTL_ACTIONS, CTL_PROFILE, CTL_ENABLED, CTL_UP, CTL_DOWN, CTL_REMOVE, CTL_NEW_ITEM, CTL_SAVE_ITEM,
       CTL_MESSAGE, CTL_MONITOR_SELECT };

static const WCHAR *reactions[]={L"Как обычно",L"Продолжать показ",L"Пауза",L"Выгрузить",L"Без звука"};
static const WCHAR *commands[]={L"Пауза / Продолжить",L"Пауза",L"Авторежим",L"Выгрузить",
    L"Следующие обои",L"Предыдущий шаг",L"Включить / выключить звук",L"Тише на 5 %",L"Громче на 5 %",
    L"Применить раскладку",L"Открыть библиотеку",L"Показать статус"};
static_assert(WD_LEN(commands)==WD_KEY_COUNT && WD_LEN(reactions)==WD_RULE_COUNT);

typedef struct {
    Library *ui;
    HWND window;
    bool keys,busy,loaded,offline;
    unsigned conflicts;
    int selected;
    WdProfiles profiles;
    WdBindings items;
} Dialog;

static void message(Dialog *d,const WCHAR *text)
{
    SetDlgItemTextW(d->window,CTL_MESSAGE,text);
}

static int selected(HWND w,int id)
{
    return (int)SendDlgItemMessageW(w,id,CB_GETCURSEL,0,0);
}

static int count(const Dialog *d)
{
    return (int)(d->keys ? d->items.key_count : d->items.count);
}

static int64_t identifier(Dialog *d,int n)
{
    if (n<0 || n>=count(d)) return 0;
    return d->keys ? d->items.keys[n].id : d->items.rules[n].id;
}

static void lock(Dialog *d,bool busy)
{
    d->busy=busy;
    HWND w=d->window;
    bool ready=!busy && d->loaded;
    for (int id=CTL_LIST;id<=CTL_MONITOR_SELECT;id++) if (id!=CTL_MESSAGE && GetDlgItem(w,id))
        EnableWindow(GetDlgItem(w,id),ready);
    if (!ready) return;
    bool exists=d->selected>=0;
    EnableWindow(GetDlgItem(w,CTL_REMOVE),exists);
    if (!d->keys) {
        EnableWindow(GetDlgItem(w,CTL_UP),exists && d->selected>0);
        EnableWindow(GetDlgItem(w,CTL_DOWN),exists && d->selected+1<count(d));
    } else {
        int action=selected(w,CTL_ACTIONS);
        EnableWindow(GetDlgItem(w,CTL_MONITOR_SELECT),action==WD_KEY_NEXT || action==WD_KEY_PREVIOUS);
        EnableWindow(GetDlgItem(w,CTL_PROFILE),action==WD_KEY_PROFILE);
    }
}

static void edit(Dialog *d,int n)
{
    HWND w=d->window;
    d->selected=n>=0 && n<count(d) ? n : -1;
    SendDlgItemMessageW(w,CTL_LIST,LB_SETCURSEL,d->selected,0);
    int64_t profile=0;
    if (d->keys) {
        WdShortcut k=d->selected>=0 ? d->items.keys[n] : (WdShortcut){};
        unsigned mods=(k.mods&MOD_CONTROL ? HOTKEYF_CONTROL : 0) |
            (k.mods&MOD_ALT ? HOTKEYF_ALT : 0) | (k.mods&MOD_SHIFT ? HOTKEYF_SHIFT : 0);
        SendDlgItemMessageW(w,CTL_INPUT,HKM_SETHOTKEY,MAKEWORD(k.key,mods),0);
        SendDlgItemMessageW(w,CTL_ACTIONS,CB_SETCURSEL,k.action,0);
        SendDlgItemMessageW(w,CTL_MONITOR_SELECT,CB_SETCURSEL,k.screen,0);
        profile=k.profile;
    } else {
        WdRule r=d->selected>=0 ? d->items.rules[n] : (WdRule){.target=L"",.enabled=true};
        SetDlgItemTextW(w,CTL_INPUT,r.target);
        SendDlgItemMessageW(w,CTL_ACTIONS,CB_SETCURSEL,r.reaction,0);
        CheckDlgButton(w,CTL_ENABLED,r.enabled ? BST_CHECKED : BST_UNCHECKED);
        profile=r.profile;
    }
    unsigned index=0;
    for (unsigned i=0;i<d->profiles.count;i++) if (d->profiles.items[i].id==profile) index=i+1;
    SendDlgItemMessageW(w,CTL_PROFILE,CB_SETCURSEL,index,0);
    if (d->offline) message(d,L"Контроллер недоступен. Настройки загрузятся при следующем запуске.");
    else if (d->keys && d->selected>=0 && (d->conflicts&(1u<<n)))
        message(d,L"Сочетание занято. Измените его или повторите регистрацию.");
    else message(d,d->selected>=0 ? L"Редактирование выбранной записи" :
                 d->keys ? L"Новое сочетание" : L"Новое правило");
    lock(d,false);
}

static void populate(Dialog *d,int64_t current)
{
    HWND w=d->window;
    HWND list=GetDlgItem(w,CTL_LIST);
    SendMessageW(list,WM_SETREDRAW,FALSE,0);
    SendMessageW(list,LB_RESETCONTENT,0,0);
    SendDlgItemMessageW(w,CTL_PROFILE,CB_RESETCONTENT,0,0);
    SendDlgItemMessageW(w,CTL_PROFILE,CB_ADDSTRING,0,(LPARAM)(d->keys ? L"Выберите раскладку" : L"Не менять"));
    for (unsigned i=0;i<d->profiles.count;i++)
        SendDlgItemMessageW(w,CTL_PROFILE,CB_ADDSTRING,0,(LPARAM)d->profiles.items[i].name);
    int pick=-1;
    HDC dc=GetDC(list);
    HFONT font=(HFONT)SendMessageW(list,WM_GETFONT,0,0);
    HGDIOBJ old=SelectObject(dc,font);
    int width=1;
    for (int i=0;i<count(d);i++) {
        WCHAR label[WD_TITLE+200];
        const WCHAR *action,*prefix;
        int64_t profile;
        WCHAR target[WD_TITLE]={};
        if (d->keys) {
            WdShortcut k=d->items.keys[i];
            wd_key_format(&k,target,WD_LEN(target));
            action=commands[k.action];
            profile=k.profile;
            prefix=(d->conflicts&(1u<<i)) ? L"Занято   ·   " : L"";
        } else {
            WdRule r=d->items.rules[i];
            const WCHAR *p=r.target;
            if (wcslen(p)>=WD_LEN(target)) p+=wcslen(p)-WD_LEN(target)+1;
            wd_copy(target,WD_LEN(target),p);
            action=reactions[r.reaction];
            profile=r.profile;
            prefix=!r.enabled ? L"Отключено   ·   " : L"";
        }
        const WCHAR *name=L"";
        for (unsigned j=0;j<d->profiles.count;j++) if (d->profiles.items[j].id==profile) name=d->profiles.items[j].name;
        swprintf(label,WD_LEN(label),L"%ls%ls   ·   %ls%ls%ls",prefix,target,action,profile ? L"   ·   " : L"",name);
        SIZE text={};
        if (GetTextExtentPoint32W(dc,label,(int)wcslen(label),&text) && text.cx+12>width) width=text.cx+12;
        SendMessageW(list,LB_ADDSTRING,0,(LPARAM)label);
        if (identifier(d,i)==current) pick=i;
    }
    SelectObject(dc,old);
    ReleaseDC(list,dc);
    SendMessageW(list,LB_SETHORIZONTALEXTENT,width,0);
    SendMessageW(list,WM_SETREDRAW,TRUE,0);
    InvalidateRect(list,nullptr,TRUE);
    edit(d,pick<0 && count(d) ? 0 : pick);
}

static bool values(Dialog *d,BindingJob *b)
{
    HWND w=d->window;
    int n=selected(w,CTL_PROFILE);
    int64_t profile=n>0 && n<=(int)d->profiles.count ? d->profiles.items[n-1].id : 0;
    int action=selected(w,CTL_ACTIONS);
    int64_t id=identifier(d,d->selected);
    if (d->keys) {
        LRESULT chord=SendDlgItemMessageW(w,CTL_INPUT,HKM_GETHOTKEY,0,0);
        BYTE mods=HIBYTE(chord);
        if (action==WD_KEY_PROFILE && !profile) {
            message(d,L"Выберите раскладку. Создать её можно на вкладке «Экраны».");
            return false;
        }
        b->key=(WdShortcut){.id=id,.action=(WdKeyAction)action,.key=LOBYTE(chord),
            .mods=(mods&HOTKEYF_CONTROL ? MOD_CONTROL : 0) | (mods&HOTKEYF_ALT ? MOD_ALT : 0) |
                  (mods&HOTKEYF_SHIFT ? MOD_SHIFT : 0),
            .profile=action==WD_KEY_PROFILE ? profile : 0,
            .screen=action==WD_KEY_NEXT || action==WD_KEY_PREVIOUS ? (unsigned)selected(w,CTL_MONITOR_SELECT) : 0};
        if (!wd_key_valid(&b->key)) {
            message(d,L"Укажите Ctrl или Alt и букву A–Z, цифру или клавишу F1–F24, кроме F12.");
            return false;
        }
    } else {
        GetDlgItemTextW(w,CTL_INPUT,b->target,WD_PATH);
        b->rule=(WdRule){.id=id,.target=b->target,.reaction=(WdReaction)action,.profile=profile,
            .enabled=IsDlgButtonChecked(w,CTL_ENABLED)==BST_CHECKED};
    }
    return true;
}

static void request(Dialog *d,EditOp op)
{
    if (d->busy) return;
    Task *job=calloc(1,sizeof(*job));
    if (!job || !(job->binding=calloc(1,sizeof(BindingJob)))) {
        wd_dispose(job);
        message(d,wd_error(E_OUTOFMEMORY));
        return;
    }
    job->type=JOB_BINDINGS;
    job->serial=d->ui->control_serial;
    job->id=identifier(d,d->selected);
    job->binding->keys=d->keys;
    job->binding->op=op;
    if (op==EDIT_SAVE && !values(d,job->binding)) { wd_dispose(job); return; }
    lock(d,true);
    message(d,op==EDIT_READ ? L"Загрузка…" : L"Применение настроек…");
    wd_submit(&d->ui->worker,job);
}

void ui_controls_received(Library *ui,Task *job)
{
    if (!ui->control_dialog || job->serial!=ui->control_serial) {
        if (FAILED(job->result)) ui_toast(ui,wd_error(job->result),true);
        return;
    }
    Dialog *d=(Dialog *)GetWindowLongPtrW(ui->control_dialog,DWLP_USER);
    if (!d || d->ui!=ui) return;
    if (FAILED(job->result)) {
        lock(d,false);
        message(d,job->result==WD_E_DUPLICATE ? L"Такое сочетание уже назначено в WallpaperDesk." :
            job->result==E_INVALIDARG ? L"Укажите имя файла или абсолютный путь без масок." :
            wd_error(job->result));
        return;
    }
    d->loaded=true;
    d->offline=FAILED(job->status.result);
    d->conflicts=job->status.key_conflicts;
    wd_profiles_free(&d->profiles);
    wd_bindings_free(&d->items);
    d->items=job->binding->loaded;
    job->binding->loaded=(WdBindings){};
    d->profiles=job->profiles;
    job->profiles=(WdProfiles){};
    populate(d,job->id);
    if (job->binding->op==EDIT_SAVE && !d->offline &&
        (!d->keys || d->selected<0 || !(d->conflicts&(1u<<d->selected))))
        message(d,L"Настройки сохранены");
    if (job->binding->op!=EDIT_READ) ui_request(ui,JOB_STATUS,(WdCommand){});
}

static void browse(Dialog *d)
{
    WCHAR *buffer=calloc(WD_PATH,sizeof(WCHAR));
    if (!buffer) return;
    OPENFILENAMEW dialog={.lStructSize=sizeof(dialog),.hwndOwner=d->window,
        .lpstrFilter=L"Программы (*.exe)\0*.exe\0Все файлы\0*.*\0",.lpstrFile=buffer,.nMaxFile=WD_PATH,
        .lpstrTitle=L"Выбрать программу",.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER|OFN_HIDEREADONLY};
    if (GetOpenFileNameW(&dialog)) SetDlgItemTextW(d->window,CTL_INPUT,buffer);
    free(buffer);
}

static INT_PTR CALLBACK procedure(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    Dialog *d=(Dialog *)GetWindowLongPtrW(w,DWLP_USER);
    if (msg==WM_INITDIALOG) {
        d=(Dialog *)lp;
        SetWindowLongPtrW(w,DWLP_USER,lp);
        d->window=d->ui->control_dialog=w;
        if (d->ui->testing) SetWindowPos(w,HWND_BOTTOM,-31000,-31000,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
        int n=d->keys ? WD_KEY_COUNT : WD_RULE_COUNT;
        for (int i=0;i<n;i++) SendDlgItemMessageW(w,CTL_ACTIONS,CB_ADDSTRING,0,(LPARAM)(d->keys ? commands[i] : reactions[i]));
        if (d->keys) {
            for (int i=0;i<WD_MAX_OUTPUTS;i++) {
                WCHAR text[48];
                swprintf(text,WD_LEN(text),L"Экран %d%ls",i+1,i<d->ui->status.count ? L"" : L"  ·  отключён");
                SendDlgItemMessageW(w,CTL_MONITOR_SELECT,CB_ADDSTRING,0,(LPARAM)text);
            }
        } else SendDlgItemMessageW(w,CTL_INPUT,EM_SETLIMITTEXT,WD_PATH-1,0);
        request(d,EDIT_READ);
        return TRUE;
    }
    if (!d) return FALSE;
    if (msg==WM_DESTROY) { d->ui->control_dialog=nullptr; return TRUE; }
    if (msg!=WM_COMMAND) return FALSE;
    int id=LOWORD(wp);
    if (id==IDCANCEL) { EndDialog(w,IDCANCEL); return TRUE; }
    if (d->busy || !d->loaded) return FALSE;
    if (id==CTL_LIST && HIWORD(wp)==LBN_SELCHANGE) edit(d,(int)SendDlgItemMessageW(w,CTL_LIST,LB_GETCURSEL,0,0));
    else if (id==CTL_ACTIONS && HIWORD(wp)==CBN_SELCHANGE) lock(d,false);
    else if (id==CTL_BROWSE) browse(d);
    else if (id==CTL_NEW_ITEM) { edit(d,-1); SetFocus(GetDlgItem(w,CTL_INPUT)); }
    else if (id==IDOK || id==CTL_SAVE_ITEM) request(d,EDIT_SAVE);
    else if (id==CTL_UP) request(d,d->keys ? EDIT_RETRY : EDIT_UP);
    else if (id==CTL_DOWN && !d->keys) request(d,EDIT_DOWN);
    else if (id==CTL_REMOVE && d->selected>=0) {
        if (MessageBoxW(w,d->keys ? L"Удалить это сочетание?" : L"Удалить это правило?",WD_ID,
                        MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES) request(d,EDIT_DELETE);
    } else return FALSE;
    return TRUE;
}

void ui_controls(Library *ui,bool keyboard)
{
    Dialog d={.ui=ui,.keys=keyboard,.selected=-1};
    ui->control_serial++;
    INT_PTR result=DialogBoxParamW(nullptr,MAKEINTRESOURCEW(keyboard ? 244 : 243),ui->window,procedure,(LPARAM)&d);
    ui->control_dialog=nullptr;
    wd_bindings_free(&d.items);
    wd_profiles_free(&d.profiles);
    if (result<0) ui_toast(ui,L"Не удалось открыть окно настроек",true);
}
