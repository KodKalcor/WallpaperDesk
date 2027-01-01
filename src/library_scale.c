#include "library.h"
#include <commdlg.h>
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

WdScaleChoice ui_scale_choice(Library *ui,const WdItem *v)
{
    WdScreen *s=wd_screen(ui);
    WdRect screens[WD_MAX_OUTPUTS]={};
    unsigned n=0,mask=0;
    if (s && s->layout!=WD_SINGLE) {
        for (int i=0;i<ui->status.count && i<WD_MAX_OUTPUTS;i++)
            if (s->members&(1u<<i)) screens[n++]=ui->status.screen[i].bounds;
        if (s->layout==WD_SPAN && n) {
            screens[0]=wd_layout_bounds(screens,n);
            n=1;
        }
    }
    if (!n) screens[n++]=s ? s->bounds : (WdRect){0,0,1920,1080};
    for (int i=0;i<WD_SCALE_COUNT;i++) {
        int x,y;
        if (!wd_scale_dimensions(v->width,v->height,(WdScaleTarget)i,&x,&y)) continue;
        if (wd_scale_reserve(wd_scale_bitrate(x,y,v->fps1000),v->duration)<=WD_SCALE_MAX_BYTES)
            mask|=1u<<i;
    }
    return wd_scale_choice(v->width,v->height,screens,n,ui->scale.fit,mask);
}

static void release_images(ScalePanel *p)
{
    for (unsigned i=0;i<WD_LEN(p->images);i++) {
        wd_texture_free(p->images[i]);
        p->images[i]=nullptr;
    }
    p->patch_w=p->patch_h=0;
}

static void end_compare(ScalePanel *p)
{
    if (p->thread && p->work->sample) {
        p->stopping=true;
        InterlockedExchange(&p->work->cancel,1);
    }
    p->comparing=false;
    release_images(p);
}

void ui_scale_leave(Library *ui)
{
    end_compare(&ui->scale);
    ui->scale.visible=false;
}

void ui_scale_lost(Library *ui)
{
    ScalePanel *p=&ui->scale;
    release_images(p);
    if (p->comparing && !p->thread) p->sample_error=E_FAIL;
}

void ui_scale_open(Library *ui,WdItem *v)
{
    ScalePanel *p=&ui->scale;
    if (p->thread && p->work->sample && p->stopping) {
        ui_toast(ui,L"Завершается просмотр кадра. Попробуйте ещё раз.",false);
        return;
    }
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
            *p=(ScalePanel){.source=v->id,.detail=WD_DETAIL_BALANCED};
        p->fit=from_list ? ui->list.steps[ui->step].fit : ui->fit;
        if (!p->manual_size && !p->output) {
            WdScaleChoice choice=ui_scale_choice(ui,v);
            if (choice.target<WD_SCALE_COUNT) p->target=choice.target;
            else {
                // Keep a valid size selected for frame comparison even
                // when every full export would exceed the file limit.
                for (int i=0,x,y;i<WD_SCALE_COUNT;i++)
                    if (wd_scale_dimensions(v->width,v->height,(WdScaleTarget)i,&x,&y)) {
                        p->target=(WdScaleTarget)i;
                        break;
                    }
            }
        }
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

static bool choose_destination(Library *ui,WdScaleWork *work,const WdItem *source,int width,int height)
{
    WdStamp before=source->stamp;
    wd_scale_filename(work->destination,source->path,width,height,work->detail);
    OPENFILENAMEW dialog={
        .lStructSize=sizeof(dialog),.hwndOwner=ui->window,
        .lpstrTitle=L"Создать новую копию видео",.lpstrDefExt=L"mp4",
        .lpstrFilter=L"Видео MPEG-4 (*.mp4)\0*.mp4\0",
        .lpstrFile=work->destination,.nMaxFile=WD_PATH,
        .Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_HIDEREADONLY|
               OFN_DONTADDTORECENT|OFN_NOTESTFILECREATE
    };
    // Never ask the user to confirm an overwrite. The worker refuses an
    // occupied name both before encoding and when publishing the new file.
    if (!GetSaveFileNameW(&dialog)) {
        if (CommDlgExtendedError()) ui_toast(ui,L"Не удалось выбрать место для копии.",true);
        return false;
    }
    // The modal dialog pumps messages. The catalog can change underneath it.
    ScalePanel *p=&ui->scale;
    WdItem *v=wd_find_item(ui,work->source);
    if (!p->visible || p->thread || p->comparing || p->source!=work->source ||
        p->target!=work->target || p->detail!=work->detail) return false;
    if (!v || v->missing || memcmp(&before,&v->stamp,sizeof(before))) {
        ui_toast(ui,L"Видео изменилось. Выберите его заново.",true);
        return false;
    }
    return true;
}

static void start(Library *ui,bool preview,bool save_as)
{
    ScalePanel *p=&ui->scale;
    WdItem *v=wd_find_item(ui,p->source);
    int w,h;
    if (p->thread) return;
    if (!v || v->missing || v->kind!=WD_VIDEO ||
        !wd_scale_dimensions(v->width,v->height,p->target,&w,&h)) {
        if (preview) {
            release_images(p);
            p->sample_error=WD_E_MOVED;
        }
        return;
    }
    if (v->duration<=0 || v->duration>WD_SCALE_MAX_TIME ||
        (!preview && wd_scale_reserve(wd_scale_bitrate(w,h,v->fps1000),v->duration)>WD_SCALE_MAX_BYTES)) {
        if (preview) p->sample_error=WD_E_TOO_BIG;
        else p->error=WD_E_TOO_BIG;
        return;
    }
    WdScaleWork *work=calloc(1,sizeof(*work));
    if (work) {
        work->source=p->source;
        work->target=p->target;
        work->detail=p->detail;
        if (save_as && !choose_destination(ui,work,v,w,h)) {
            free(work);
            return;
        }
    }
    p->work=work;
    p->stopping=false;
    if (preview) {
        p->sample_error=S_OK;
        if (p->work) {
            p->work->sample=p->sample;
            p->work->pair=malloc(sizeof(*p->work->pair));
            if (!p->work->pair) {
                free(p->work);
                p->work=nullptr;
            }
        }
    } else {
        p->output=0;
        p->cached=false;
        p->error=S_OK;
    }
    if (p->work)
        p->thread=CreateThread(nullptr,0,render,p->work,0,nullptr);
    if (!p->thread) {
        HRESULT hr=p->work ? HRESULT_FROM_WIN32(GetLastError()) : E_OUTOFMEMORY;
        if (preview) {
            release_images(p);
            p->sample_error=hr;
        }
        else p->error=hr;
        if (p->work) free(p->work->pair);
        free(p->work);
        p->work=nullptr;
    } else SetTimer(ui->window,UI_SCALE_TIMER,preview ? 30 : 120,nullptr);
}

static void divide(Library *ui,int at)
{
    ScalePanel *p=&ui->scale;
    if (!p->comparing || !p->images[0]) return;
    int next=at<0 ? 0 : at>1000 ? 1000 : at;
    if (p->split==next) return;
    p->split=next;
    ui_redraw(ui);
}

void ui_scale_slide(Library *ui,int x)
{
    const Action *a=wd_action(ui,UI_SCALE_SPLIT);
    if (a && a->bounds.w>0) divide(ui,MulDiv(x-a->bounds.x,1000,a->bounds.w));
}

void ui_scale_key(Library *ui,WPARAM key)
{
    ScalePanel *p=&ui->scale;
    if (key=='S' && GetKeyState(VK_CONTROL)<0 && GetKeyState(VK_SHIFT)<0 &&
        !p->comparing && wd_action(ui,UI_SCALE_SAVE_AS)) {
        ui_activate(ui,UI_SCALE_SAVE_AS);
        return;
    }
    if (!p->comparing) return;
    if (key==VK_HOME || key==VK_END) divide(ui,key==VK_HOME ? 0 : 1000);
    if (key==VK_LEFT || key==VK_RIGHT) divide(ui,p->split+(key==VK_RIGHT ? 25 : -25));
    if (key>='1' && key<='3') ui_activate(ui,UI_SCALE_FRAME+(int)(key-'1'));
}

void ui_scale_action(Library *ui,int id)
{
    ScalePanel *p=&ui->scale;
    if (id==UI_SCALE) {
        if (!p->visible) ui_scale_open(ui,wd_selected(ui));
    } else if (id==UI_SCALE_BACK || id==UI_SCALE_DONE) {
        if (p->comparing) {
            end_compare(p);
            ui->focus=0;
            return;
        }
        ui_scale_leave(ui);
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
    else if (id==UI_SCALE_SPLIT && p->comparing) divide(ui,500);
    else if (id==UI_SCALE_ZOOM && p->comparing) p->zoom=!p->zoom;
    else if (id==UI_SCALE_CANCEL && p->thread) {
        p->stopping=true;
        InterlockedExchange(&p->work->cancel,1);
    } else if (p->thread) return;
    else if (id==UI_SCALE_COMPARE) {
        if (!p->comparing) {
            p->sample=50;
            p->split=500;
            p->comparing=true;
            ui->focus=0;
        }
        start(ui,true,false);
    }
    else if (id>=UI_SCALE_FRAME && id<UI_SCALE_FRAME_END && p->comparing) {
        unsigned sample=15+35*(unsigned)(id-UI_SCALE_FRAME);
        if (p->sample==sample && p->images[0] && SUCCEEDED(p->sample_error)) return;
        p->sample=sample;
        start(ui,true,false);
    }
    else if ((id==UI_SCALE_START || id==UI_SCALE_SAVE_AS) && !p->comparing)
        start(ui,false,id==UI_SCALE_SAVE_AS);
    else if (id==UI_SCALE_USE && p->output && !p->comparing) {
        if (ui_lists_use_copy(ui)) *p=(ScalePanel){};
        else ui_toast(ui,L"Шаг изменился или копия недоступна. Проверьте плейлист.",true);
    }
    else if (id==UI_SCALE_RESULT && p->output && !p->comparing) {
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
        if (id<UI_SCALE_DETAIL) {
            target=(WdScaleTarget)(id-UI_SCALE_SIZE);
            p->manual_size=true;
        }
        else detail=(WdDetail)(id-UI_SCALE_DETAIL);
        if (target!=p->target || detail!=p->detail) {
            p->target=target;
            p->detail=detail;
            p->output=0;
            p->error=S_OK;
            if (p->comparing) start(ui,true,false);
        }
    }
}

static void close_job(ScalePanel *p)
{
    CloseHandle(p->thread);
    p->thread=nullptr;
    free(p->work->pair);
    free(p->work);
    p->work=nullptr;
    p->stopping=false;
}

static void show_pair(Library *ui)
{
    ScalePanel *p=&ui->scale;
    if (!p->comparing || p->stopping) return;
    WdComparison *pair=p->work->pair;
    p->sample_error=p->work->result;
    release_images(p);
    if (FAILED(p->sample_error)) return;
    if (!ui->draw || !pair) { p->sample_error=E_FAIL; return; }
    for (unsigned i=0;i<WD_LEN(p->images);i++) {
        WdImage view={.w=pair->width,.h=pair->height,.pixels=pair->pixels[i]};
        p->images[i]=wd_texture(ui->draw,&view);
        if (!p->images[i]) {
            p->sample_error=E_OUTOFMEMORY;
            release_images(p);
            return;
        }
    }
    p->patch_w=pair->width;
    p->patch_h=pair->height;
    p->sample_ms=p->work->sample_ms;
}

void ui_scale_tick(Library *ui)
{
    ScalePanel *p=&ui->scale;
    if (!p->thread) return;
    if (WaitForSingleObject(p->thread,0)==WAIT_TIMEOUT) {
        SetTimer(ui->window,UI_SCALE_TIMER,p->work->sample ? 30 : 120,nullptr);
        if (p->work->sample) return;
    } else if (p->work->sample) {
        show_pair(ui);
        close_job(p);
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
    if (!ui->scale.thread || ui->testing || ui->scale.stopping || ui->scale.work->sample) return true;
    return MessageBoxW(ui->window,L"Отменить обработку и закрыть окно?\n\n"
        L"Чтобы продолжить обработку в фоне, оставьте окно открытым или сверните его.",
        L"Апскейл видео",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES;
}

void ui_scale_close(Library *ui)
{
    ScalePanel *p=&ui->scale;
    release_images(p);
    if (p->thread) {
        InterlockedExchange(&p->work->cancel,1);
        WaitForSingleObject(p->thread,INFINITE);
        close_job(p);
    }
}
