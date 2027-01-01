#include "mobile.h"
#include "export.h"
#include "proof.h"
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The file job never holds a scene, view or a pointer into an editable
// playlist. A disconnected scene cannot receive a late completion.
typedef struct {
    WdExport work;
    WdExportResult result;
    unsigned row;
    char *source;
} Copy;

static Copy *active,*ready,*shown;
static WdProof proof;
static uintptr_t token;
static const char *notice;

static void discard(Copy *job)
{
    if (!job) return;
    free(job->source);
    free(job->work.path);
    free(job->work.comparison);
    free(job);
}

static bool selected(void)
{
    return ui.row<ui.draft.plan.deck.count && ui.draft.video[ui.row] && ui.draft.plan.paths[ui.row];
}

static bool matches(const Copy *job)
{
    return job && selected() && job->row==ui.row &&
           !strcmp(ui.draft.plan.paths[ui.row],job->source);
}

void mobile_scale_layout(void)
{
    if (!shown || !ui.compare_open) return;
    double amount=A0(float,ui.controls[SCALE_SPLIT],"value");
    double zoom=ui.zoom ? A0(double,ui.proof,"contentScaleFactor") : 0;
    wd_proof_move(&proof,wd_box(ui.proof,"bounds").size,amount,zoom);
}

static void clear_frame(void)
{
    wd_proof_clear(&proof);
    discard(shown);
    shown=nullptr;
}

static void close_frame(void)
{
    if (active && active->work.comparison) atomic_store(&active->work.cancel,true);
    clear_frame();
    ui.compare_open=false;
    ui.zoom=false;
}

static void title(int item,const char *label)
{
    A2(void,ui.controls[item],"setTitle:forState:",Obj,wd_string(label),unsigned long,0);
}

void mobile_scale_update(void)
{
    bool running=active!=nullptr,can_use=matches(ready);
    bool loading=active && active->work.comparison;
    if (ui.compare_open && ((shown && !matches(shown)) || (loading && !matches(active)) || !selected())) {
        close_frame();
        mobile_size();
    }
    FLAG(ui.controls[UPSCALE],"setEnabled:",selected() || running || ready || ui.scale_open);
    title(UPSCALE,ui.scale_open ? "Свернуть апскейл" : running ? "Апскейл выполняется" :
                  ready ? "Копия готова" : "Апскейл видео");
    FLAG(ui.controls[SCALE_TARGET],"setEnabled:",!running);
    FLAG(ui.controls[SCALE_DETAIL],"setEnabled:",!running);
    FLAG(ui.controls[SCALE_COMPARE],"setEnabled:",ui.compare_open || (!running && selected()));
    title(SCALE_COMPARE,ui.compare_open ? "Закрыть сравнение" : "Сравнить кадр");
    FLAG(ui.controls[SCALE_SAMPLE],"setEnabled:",!running && selected());
    FLAG(ui.controls[SCALE_SPLIT],"setEnabled:",shown!=nullptr);
    FLAG(ui.controls[SCALE_ZOOM],"setEnabled:",shown!=nullptr);
    title(SCALE_ZOOM,ui.zoom ? "Целиком" : "1:1");
    FLAG(ui.controls[SCALE_START],"setEnabled:",!loading && (running || selected()));
    FLAG(ui.controls[SCALE_USE],"setEnabled:",!running && can_use);
    title(SCALE_START,running ? "Остановить обработку" : "Создать копию");
    char text[256];
    if (loading) {
        snprintf(text,sizeof(text),"%s",ui.compare_open ? "Подготовка кадра…" : "Отмена сравнения…");
    } else if (active) {
        snprintf(text,sizeof(text),"Обработка на устройстве · %d %%\nОставьте приложение открытым.",
                 atomic_load(&active->work.permille)/10);
    } else if (ui.compare_open && !shown && notice) {
        snprintf(text,sizeof(text),"%s",notice);
    } else if (ready) {
        snprintf(text,sizeof(text),"%s · %d×%d\n%s",ready->work.cached ? "Найдена копия" : "Копия готова",
                 ready->work.width,ready->work.height,can_use ? "Сохранено в «Файлах»." :
                 "Выберите исходный шаг или откройте копию в «Файлах».");
    } else if (shown) {
        snprintf(text,sizeof(text),"%d×%d · До сжатия H.264\nДвигайте ползунок под кадром.",
                 shown->work.width,shown->work.height);
    } else {
        snprintf(text,sizeof(text),"%s",notice ? notice : selected() ?
                 "Копия MP4 появится в «Файлах». Исходник сохранится. Для звука нужна дорожка AAC." :
                 "Выберите шаг с видео.");
    }
    PUT(ui.scale_hint,"setText:",wd_string(text));
}

static void progress(void *context)
{
    if (!active || active->work.comparison || token!=(uintptr_t)context || !ui.connected) return;
    if (ui.active && ui.scale_open) mobile_scale_update();
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,200*NSEC_PER_MSEC),
                     dispatch_get_main_queue(),context,progress);
}

static void finished(void *context)
{
    Copy *job=context;
    if (job!=active) { discard(job); return; }
    active=nullptr;
    if (job->work.comparison) {
        if (ui.connected && ui.active && ui.compare_open && matches(job) &&
            !atomic_load(&job->work.cancel)) {
            if (job->result!=WD_EXPORT_READY) notice=wd_export_message(job->result);
            else if (!wd_proof_show(&proof,GET(ui.proof,"layer"),job->work.comparison))
                notice="Не удалось показать кадр.";
            else {
                free(job->work.comparison);
                job->work.comparison=nullptr;
                shown=job;
                job=nullptr;
                mobile_scale_layout();
            }
        } else if (ui.compare_open) {
            close_frame();
            mobile_size();
        }
        discard(job);
    } else {
        notice=wd_export_message(job->result);
        if (job->result==WD_EXPORT_READY) ready=job;
        else discard(job);
    }
    if (ui.connected) mobile_scale_update();
}

static void encode(void *context)
{
    Copy *job=context;
    job->result=wd_export(&job->work);
    dispatch_async_f(dispatch_get_main_queue(),job,finished);
}

bool mobile_scale_stop(bool disconnect)
{
    bool busy=active!=nullptr;
    if (active) atomic_store(&active->work.cancel,true);
    if (ui.compare_open) {
        close_frame();
        if (!disconnect) mobile_size();
    }
    if (disconnect) {
        active=nullptr;
        discard(ready);
        ready=nullptr;
        notice=nullptr;
    }
    return busy;
}

static void start(bool preview)
{
    if (!selected() || !ui.active || active) return;
    Copy *job=calloc(1,sizeof(*job));
    if (!job || !(job->source=strdup(ui.draft.plan.paths[ui.row])) ||
        (preview && !(job->work.comparison=malloc(sizeof(WdComparison))))) {
        discard(job);
        notice="Недостаточно памяти для обработки.";
        return;
    }
    job->row=ui.row;
    job->work.input=job->source;
    job->work.target=(int)A0(long,ui.controls[SCALE_TARGET],"selectedSegmentIndex");
    if (job->work.target==WD_EXPORT_SCREEN) {
        Obj screen=GET(ui.window,"screen");
        if (screen) {
            Extent size=wd_box(screen,"bounds").size;
            job->work.screen=wd_export_pixels(size.w,size.h,A0(double,screen,"scale"));
        }
        job->work.fit=(WdFit)A0(long,ui.fit,"selectedSegmentIndex");
    }
    job->work.detail=(WdDetail)A0(long,ui.controls[SCALE_DETAIL],"selectedSegmentIndex");
    job->work.sample=(unsigned)A0(long,ui.controls[SCALE_SAMPLE],"selectedSegmentIndex");
    active=job;
    token++;
    if (!preview) progress((void *)token);
    dispatch_async_f(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW,0),job,encode);
}

void mobile_scale(int action)
{
    if (action==SCALE_SPLIT || action==SCALE_ZOOM) {
        if (action==SCALE_ZOOM) {
            ui.zoom=!ui.zoom;
            title(SCALE_ZOOM,ui.zoom ? "Целиком" : "1:1");
        }
        mobile_scale_layout();
        return;
    }
    if (action==UPSCALE) {
        ui.scale_open=!ui.scale_open;
        if (!ui.scale_open) close_frame();
        mobile_size();
        if (ui.scale_open) {
            Point offset={0,518};
            A2(void,ui.scroll,"setContentOffset:animated:",Point,offset,bool,true);
        }
    } else if (action==SCALE_COMPARE) {
        notice=nullptr;
        if (ui.compare_open) close_frame();
        else if (!active && ui.scale_open && selected()) {
            ui.compare_open=true;
            A1(void,ui.controls[SCALE_SPLIT],"setValue:",float,0.5f);
            start(true);
        }
        mobile_size();
        if (ui.compare_open) {
            Point offset={0,612};
            A2(void,ui.scroll,"setContentOffset:animated:",Point,offset,bool,true);
        }
    } else if (!active && action==SCALE_USE && matches(ready)) {
        // Replace the one matching path. The current time of day, duration,
        // fit and every other use of that video remain untouched.
        close_frame();
        mobile_size();
        char **path=&ui.draft.plan.paths[ui.row];
        free(*path);
        *path=ready->work.path;
        ready->work.path=nullptr;
        discard(ready);
        ready=nullptr;
        notice="Копия выбрана для этого шага. Запустите обновлённый список.";
        mobile_refresh(ui.row);
    } else if (!active && (action==SCALE_START || action==SCALE_DETAIL ||
                           action==SCALE_TARGET || action==SCALE_SAMPLE)) {
        if (action!=SCALE_SAMPLE) {
            discard(ready);
            ready=nullptr;
        }
        notice=nullptr;
        if (action==SCALE_START) {
            close_frame();
            mobile_size();
            start(false);
        } else if (ui.compare_open) {
            clear_frame();
            start(true);
        }
    }
    mobile_scale_update();
}
