#include "library.h"
#include <stdlib.h>

// This thread owns its SQLite connection and never accesses the window or
// catalog snapshot. The library remains responsive while the encoder works.
static DWORD WINAPI render(void *data)
{
    WdScaleWork *job=data;
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        WdStore *db=wd_store_open_result(&hr);
        if (db) {
            hr=wd_scale_run(job,db);
            wd_store_close(db);
        }
        CoUninitialize();
    }
    job->result=hr;
    return 0;
}

static WdScaleTarget initial_target(const WdItem *v,const WdScreen *s)
{
    int lines=s ? (s->bounds.w<s->bounds.h ? s->bounds.w : s->bounds.h) : 1080;
    int x,y;
    WdScaleTarget choice=WD_SCALE_DOUBLE;
    for (int i=WD_SCALE_HD;i<WD_SCALE_COUNT;i++) {
        if (!wd_scale_dimensions(v->width,v->height,(WdScaleTarget)i,&x,&y)) continue;
        choice=(WdScaleTarget)i;
        if ((x<y ? x : y)>=lines) break;
    }
    return choice;
}

void ui_scale_open(Library *ui,WdItem *v)
{
    ScalePanel *p=&ui->scale;
    bool from_list=ui->playlists;
    if (from_list) {
        if (ui->list_busy || ui->step<0 || ui->step>=(int)ui->list.info.count) return;
        v=wd_find_item(ui,ui->list.steps[ui->step].asset);
        if (p->thread && (!v || p->source!=v->id)) {
            ui_toast(ui,L"Дождитесь окончания обработки другого видео.",false);
            return;
        }
    }
    if (!p->thread) {
        if (!v || v->kind!=WD_VIDEO || v->missing) {
            ui_toast(ui,from_list ? L"Выберите шаг с доступным видео." : L"Выберите доступное видео в библиотеке.",true);
            return;
        }
        if (v->id!=p->source)
            *p=(ScalePanel){.source=v->id,.target=initial_target(v,wd_screen(ui)),.detail=WD_DETAIL_BALANCED};
    }
    if (from_list) {
        p->playlist=ui->list.info.id;
        p->revision=ui->list.info.revision;
        p->step=ui->step;
    } else if (!p->thread) p->playlist=0;
    p->visible=true;
    ui->layouts=ui->playlists=ui->settings=false;
    ui->toast[0]=0;
    ui->focus=0;
}

static void start(Library *ui)
{
    ScalePanel *p=&ui->scale;
    WdItem *v=wd_find_item(ui,p->source);
    int w,h;
    if (p->thread || !v || v->missing || v->kind!=WD_VIDEO ||
        !wd_scale_dimensions(v->width,v->height,p->target,&w,&h)) return;
    p->work=calloc(1,sizeof(*p->work));
    p->output=0;
    p->stopping=false;
    p->cached=false;
    if (p->work) {
        p->work->source=p->source;
        p->work->target=p->target;
        p->work->detail=p->detail;
        p->thread=CreateThread(nullptr,0,render,p->work,0,nullptr);
    }
    if (!p->thread) {
        p->error=p->work ? HRESULT_FROM_WIN32(GetLastError()) : E_OUTOFMEMORY;
        free(p->work);
        p->work=nullptr;
    } else {
        p->error=S_OK;
        SetTimer(ui->window,UI_SCALE_TIMER,120,nullptr);
    }
}

void ui_scale_action(Library *ui,int id)
{
    ScalePanel *p=&ui->scale;
    if (id==UI_SCALE) {
        if (!p->visible) ui_scale_open(ui,wd_selected(ui));
    } else if (id==UI_SCALE_BACK) {
        p->visible=false;
        ui->focus=0;
        if (p->playlist) {
            if (ui_lists_can_replace(ui)) ui->step=p->step;
            ui->list_reveal=true;
            ui_lists_action(ui,UI_PLAYLISTS);
        }
    } else if (id==UI_SCALE_PROGRESS && p->source) {
        p->visible=true;
        ui->layouts=ui->playlists=ui->settings=false;
        ui->toast[0]=0;
        ui->focus=0;
    } else if (!p->visible) return;
    else if (id==UI_SCALE_CANCEL && p->thread) {
        p->stopping=true;
        InterlockedExchange(&p->work->cancel,1);
    } else if (p->thread) return;
    else if (id==UI_SCALE_START) start(ui);
    else if (id==UI_SCALE_USE && p->output) {
        if (ui_lists_use_copy(ui)) *p=(ScalePanel){};
        else ui_toast(ui,L"Шаг изменился или копия недоступна. Проверьте плейлист.",true);
    }
    else if (id==UI_SCALE_RESULT && p->output) {
        int64_t output=p->output;
        if (!wd_find_item(ui,output)) {
            ui_catalog(ui,0);
            return;
        }
        int order=ui->order;
        *p=(ScalePanel){};
        ui_reset(ui);
        ui->selected=output;
        ui->order=order;
        wd_sort(ui);
        wd_choose(ui,ui->active);
        ui_show_active(ui);
        ui->details=ui->compact;
        ui->focus=0;
    } else if (id>=UI_SCALE_SIZE && id<UI_SCALE_DETAIL+WD_DETAIL_COUNT) {
        WdScaleTarget target=p->target;
        WdDetail detail=p->detail;
        if (id<UI_SCALE_DETAIL) target=(WdScaleTarget)(id-UI_SCALE_SIZE);
        else detail=(WdDetail)(id-UI_SCALE_DETAIL);
        if (target!=p->target || detail!=p->detail) {
            p->target=target;
            p->detail=detail;
            p->output=0;
            p->error=S_OK;
        }
    }
}

static void close_job(ScalePanel *p)
{
    CloseHandle(p->thread);
    p->thread=nullptr;
    free(p->work);
    p->work=nullptr;
    p->stopping=false;
}

void ui_scale_tick(Library *ui)
{
    ScalePanel *p=&ui->scale;
    if (!p->thread) return;
    if (WaitForSingleObject(p->thread,0)==WAIT_TIMEOUT) {
        SetTimer(ui->window,UI_SCALE_TIMER,120,nullptr);
    } else {
        p->output=p->work->output;
        p->error=p->work->result;
        p->cached=p->work->cached;
        close_job(p);
        if (p->output) {
            ui_catalog(ui,0);
            if (!p->visible) ui_toast(ui,L"Копия видео добавлена в библиотеку.",false);
        } else if (!p->visible && p->error!=HRESULT_FROM_WIN32(ERROR_CANCELLED))
            ui_toast(ui,L"Не удалось создать копию видео. Откройте раздел «Апскейл».",true);
    }
    ui_redraw(ui);
}

bool ui_scale_confirm_close(Library *ui)
{
    if (!ui->scale.thread || ui->testing || ui->scale.stopping) return true;
    return MessageBoxW(ui->window,L"Отменить обработку и закрыть окно?\n\n"
        L"Чтобы продолжить обработку в фоне, оставьте окно открытым или сверните его.",
        L"Апскейл видео",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES;
}

void ui_scale_close(Library *ui)
{
    ScalePanel *p=&ui->scale;
    if (p->thread) {
        InterlockedExchange(&p->work->cancel,1);
        WaitForSingleObject(p->thread,INFINITE);
        close_job(p);
    }
}
