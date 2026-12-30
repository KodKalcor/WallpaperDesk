#include "library.h"
#include <stdio.h>
#include <stdlib.h>

const WCHAR *ui_layout_name(WdLayout mode)
{
    switch (mode) {
    case WD_SPAN: return L"Панорама";
    case WD_DUPLICATE: return L"Дублировать";
    default: return L"Раздельно";
    }
}

const WdProfile *ui_profile(const Library *ui)
{
    for (unsigned i=0;i<ui->profiles.count;i++)
        if (ui->profiles.items[i].id==ui->profile) return &ui->profiles.items[i];
    return nullptr;
}

static void request(Library *ui,JobType type)
{
    if (ui->layout_busy) return;
    Task *job=calloc(1,sizeof(*job));
    if (!job) { ui_toast(ui,wd_error(E_OUTOFMEMORY),true); return; }
    job->type=type;
    job->id=ui->profile;
    job->command.topology=ui->status.topology;
    job->command.asset.id=ui->layout_list;
    if (type==JOB_PROFILE_SAVE && !ui_ask_name(ui,L"Сохранить раскладку",job->name)) {
        wd_dispose(job);
        return;
    }
    ui->layout_busy=wd_submit(&ui->worker,job);
}

void ui_layouts_load(Library *ui)
{
    request(ui,JOB_PROFILES);
}

void ui_layouts_reset(Library *ui)
{
    WdScreen *s=wd_screen(ui);
    unsigned all=(1u<<ui->status.count)-1;
    ui->layout_mask=s && s->layout!=WD_SINGLE ? s->members : all;
    ui->layout_mode=s && s->layout!=WD_SINGLE ? s->layout :
        ui->status.count>1 ? WD_SPAN : WD_SINGLE;
    ui->layout_current=!ui->selected;
    ui->layout_preview=(WdAssignment){ui->selected,ui->fit,ui->matte};
    ui->layout_list=0;
}

void ui_layouts_received(Library *ui,Task *job)
{
    ui->layout_busy=false;
    if (FAILED(job->result)) {
        ui_toast(ui,job->result==WD_E_DUPLICATE ? L"Раскладка с таким названием уже есть" :
            wd_error(job->result),true);
        return;
    }
    wd_profiles_free(&ui->profiles);
    ui->profiles=job->profiles;
    job->profiles=(WdProfiles){};
    wd_lists_free(&ui->sources);
    ui->sources=job->lists;
    job->lists=(WdLists){};
    ui->profile=job->id;
    if (!ui_profile(ui)) ui->profile=ui->profiles.count ? ui->profiles.items[0].id : 0;
    if (ui->layout_list && job->command.asset.id!=ui->layout_list) ui_layouts_load(ui);
    else if (ui->layout_list) {
        WdPlaylist *list=job->list;
        int pos=list && job->enabled && list->info.count>1 ? 1 : 0;
        if (list && list->info.mode==WD_DAILY) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            unsigned until,ms=((t.wHour*60u+t.wMinute)*60+t.wSecond)*1000+t.wMilliseconds;
            pos=wd_schedule(list->steps,list->info.count,ms,&until);
        }
        if (!list || list->info.id!=ui->layout_list || pos<0 || (unsigned)pos>=list->info.count) {
            ui->layout_list=0;
            ui->layout_current=true;
            ui_toast(ui,L"Плейлист пуст или недоступен. Выберите другой источник.",true);
        } else {
            WdStep step=list->steps[pos];
            ui->layout_preview=(WdAssignment){.id=step.asset,.fit=step.fit};
        }
    }
    if (job->type==JOB_PROFILE_SAVE) ui_toast(ui,L"Текущая раскладка сохранена",false);
    if (job->type==JOB_PROFILE_DELETE) ui_toast(ui,L"Раскладка удалена из сохранённых",false);
}

// Resolve the source on the same display that the command will use. A split
// without a new source keeps each monitor's own assignment, including blanks.
WdCommand ui_layout_choice(Library *ui)
{
    WdCommand c={.op=WD_GROUP,.members=ui->layout_mask,.layout=ui->layout_mode,
                 .index=ui->index,.topology=ui->status.topology};
    if (c.members && !(c.members&(1u<<c.index))) {
        c.index=0;
        while (c.index<WD_MAX_OUTPUTS && !(c.members&(1u<<c.index))) c.index++;
    }
    if (!ui->layout_current) {
        c.list=ui->layout_list!=0;
        c.asset=c.list ? (WdAssignment){.id=ui->layout_list} : ui->layout_preview;
    }
    return c;
}

static void option(HMENU menu,unsigned id,const WCHAR *label,bool selected)
{
    WCHAR text[2*WD_TITLE+1];
    size_t n=0;
    for (;*label && n+2<WD_LEN(text);label++) {
        if (*label==L'&') text[n++]=L'&';
        if (*label!=L'\t') text[n++]=*label;
    }
    text[n]=0;
    AppendMenuW(menu,MF_STRING|(selected ? MF_CHECKED : 0),id,text);
}

static void choose(Library *ui,int id)
{
    bool source=id==UI_LAYOUT_SOURCE,mode=id==UI_LAYOUT_CHOOSE;
    HMENU menu=CreatePopupMenu();
    if (!menu) return;
    if (mode) {
        for (int i=0;i<=WD_SPAN;i++) option(menu,i+1,ui_layout_name((WdLayout)i),ui->layout_mode==(WdLayout)i);
    } else if (source) {
        option(menu,1,ui->layout_mode==WD_SINGLE ? L"Сохранить обои каждого экрана" : L"Текущие обои экрана",
               ui->layout_current);
        option(menu,2,L"Выбрать файл из библиотеки…",!ui->layout_current && !ui->layout_list);
        bool first=true;
        for (unsigned i=0;i<ui->sources.count;i++) {
            WdListInfo *item=&ui->sources.items[i];
            if (!item->count) continue;
            if (first) AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
            first=false;
            option(menu,i+3,item->name,ui->layout_list==item->id);
        }
    } else {
        for (unsigned i=0;i<ui->profiles.count;i++) {
            WdProfile *p=&ui->profiles.items[i];
            option(menu,i+1,p->name,ui->profile==p->id);
        }
    }
    const Action *a=wd_action(ui,id);
    POINT pos;
    if (a) {
        pos=(POINT){MulDiv(a->bounds.x,ui->dpi,96),MulDiv(a->bounds.y+a->bounds.h+3,ui->dpi,96)};
        ClientToScreen(ui->window,&pos);
    } else GetCursorPos(&pos);
    unsigned n=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,pos.x,pos.y,ui->window,nullptr);
    DestroyMenu(menu);
    if (!n) return;
    if (mode) ui_layouts_action(ui,UI_LAYOUT_MODE+(int)n-1);
    else if (!source) {
        if (n<=ui->profiles.count) ui->profile=ui->profiles.items[n-1].id;
    } else if (n==1) {
        ui->layout_current=true;
        ui->layout_list=0;
    } else if (n==2) {
        if (!ui->library.count) { ui_toast(ui,L"Сначала добавьте файлы в библиотеку",true); return; }
        if (ui_pick_layout_file(ui,&ui->layout_preview)) {
            ui->layout_current=false;
            ui->layout_list=0;
        }
    } else if (n-3<ui->sources.count) {
        ui->layout_current=false;
        ui->layout_list=ui->sources.items[n-3].id;
        ui_layouts_load(ui);
    }
}

static void apply(Library *ui)
{
    if (ui->status.switching) {
        for (int i=0;i<ui->status.count;i++) if (ui->status.switching&(1u<<i)) {
            ui_request(ui,JOB_COMMAND,(WdCommand){.op=WD_CANCEL,.index=i,.topology=ui->status.topology});
            break;
        }
        return;
    }
    WdCommand c=ui_layout_choice(ui);
    if (!c.members || (c.layout!=WD_SINGLE && !(c.members&(c.members-1)))) {
        ui_toast(ui,c.layout==WD_SINGLE ? L"Выберите экран" : L"Для общей группы выберите хотя бы два экрана",true);
        return;
    }
    if (ui->layout_current && c.layout!=WD_SINGLE && !ui->status.screen[c.index].asset.id) {
        ui_toast(ui,L"Для группы выберите файл или плейлист",true);
        return;
    }
    ui->index=c.index;
    ui_request(ui,JOB_COMMAND,c);
}

void ui_layouts_action(Library *ui,int id)
{
    if (id==UI_LAYOUTS) {
        if (ui->layouts) return;
        ui_layouts_reset(ui);
        if (ui->playlists && ui->list.info.count) {
            ui->layout_list=ui->list.info.id;
            ui->layout_current=false;
        }
        ui->settings=ui->playlists=ui->details=false;
        ui->layouts=true;
        ui_layouts_load(ui);
    } else if (!ui->layouts) return;
    else if (id>=UI_LAYOUT_MONITOR && id<UI_LAYOUT_END) {
        int i=id>=UI_LAYOUT_NUM ? id-UI_LAYOUT_NUM : id-UI_LAYOUT_MONITOR;
        if (i<ui->status.count) ui->layout_mask^=1u<<i;
    } else if (id>=UI_LAYOUT_MODE && id<=UI_LAYOUT_MODE+WD_SPAN) {
        ui->layout_mode=(WdLayout)(id-UI_LAYOUT_MODE);
        if (ui->layout_mode==WD_SINGLE) {
            ui->layout_current=true;
            ui->layout_list=0;
        }
    } else if (id==UI_LAYOUT_ALL) ui->layout_mask=(1u<<ui->status.count)-1;
    // Applying a choice only needs the selected IDs. Loading the list of
    // saved profiles or the thumbnail must not swallow a fast Apply click.
    else if (id==UI_LAYOUT_APPLY) apply(ui);
    else if (ui->layout_busy) return;
    else if (id==UI_LAYOUT_SOURCE || id==UI_PROFILE_PICK || id==UI_LAYOUT_CHOOSE) choose(ui,id);
    else if (id==UI_LAYOUT_SAVE) request(ui,JOB_PROFILE_SAVE);
    else if (id==UI_PROFILE_APPLY && ui->profile)
        ui_request(ui,JOB_COMMAND,(WdCommand){.op=WD_PROFILE,.asset={.id=ui->profile},.topology=ui->status.topology});
    else if (id==UI_PROFILE_DELETE && ui->profile) {
        const WdProfile *p=ui_profile(ui);
        if (!p) return;
        WCHAR question[WD_SET_NAME+100];
        swprintf(question,WD_LEN(question),L"Удалить раскладку «%ls»?\nТекущие обои сохранятся.",p->name);
        int64_t selected=p->id;
        if (MessageBoxW(ui->window,question,WD_ID,MB_ICONQUESTION|MB_YESNO|MB_DEFBUTTON2)==IDYES &&
            ui->profile==selected) request(ui,JOB_PROFILE_DELETE);
    }
}
