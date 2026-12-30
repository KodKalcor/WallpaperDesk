#include "mobile.h"
#include "export.h"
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

static Copy *active,*ready;
static uintptr_t token;
static const char *notice;

static void discard(Copy *job)
{
    if (!job) return;
    free(job->source);
    free(job->work.path);
    free(job);
}

static bool selected(void)
{
    return ui.row<ui.draft.plan.deck.count && ui.draft.video[ui.row] && ui.draft.plan.paths[ui.row];
}

static bool matches(void)
{
    return ready && selected() && ready->row==ui.row &&
           !strcmp(ui.draft.plan.paths[ui.row],ready->source);
}

static void title(int item,const char *label)
{
    A2(void,ui.controls[item],"setTitle:forState:",Obj,wd_string(label),unsigned long,0);
}

void mobile_scale_update(void)
{
    bool running=active!=nullptr,can_use=matches();
    FLAG(ui.controls[UPSCALE],"setEnabled:",selected() || running || ready || ui.scale_open);
    title(UPSCALE,ui.scale_open ? "Свернуть апскейл" : running ? "Апскейл выполняется" :
                  ready ? "Копия готова" : "Апскейл видео");
    FLAG(ui.controls[SCALE_TARGET],"setEnabled:",!running);
    FLAG(ui.controls[SCALE_DETAIL],"setEnabled:",!running);
    FLAG(ui.controls[SCALE_START],"setEnabled:",running || selected());
    FLAG(ui.controls[SCALE_USE],"setEnabled:",can_use);
    title(SCALE_START,running ? "Остановить обработку" : "Создать копию");
    char text[256];
    if (active) {
        snprintf(text,sizeof(text),"Обработка на устройстве · %d %%\nОставьте приложение открытым.",
                 atomic_load(&active->work.permille)/10);
    } else if (ready) {
        snprintf(text,sizeof(text),"%s · %d×%d\n%s",ready->work.cached ? "Найдена копия" : "Копия готова",
                 ready->work.width,ready->work.height,can_use ? "Сохранено в «Файлах»." :
                 "Выберите исходный шаг или откройте копию в «Файлах».");
    } else {
        snprintf(text,sizeof(text),"%s",notice ? notice : selected() ?
                 "Копия MP4 появится в «Файлах». Исходник сохранится. Для звука нужна дорожка AAC." :
                 "Выберите шаг с видео.");
    }
    PUT(ui.scale_hint,"setText:",wd_string(text));
}

static void progress(void *context)
{
    if (!active || token!=(uintptr_t)context || !ui.connected) return;
    if (ui.active && ui.scale_open) mobile_scale_update();
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,200*NSEC_PER_MSEC),
                     dispatch_get_main_queue(),context,progress);
}

static void finished(void *context)
{
    Copy *job=context;
    if (job!=active) { discard(job); return; }
    active=nullptr;
    notice=wd_export_message(job->result);
    if (job->result==WD_EXPORT_READY) ready=job;
    else discard(job);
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
    if (disconnect) {
        active=nullptr;
        discard(ready);
        ready=nullptr;
        notice=nullptr;
    }
    return busy;
}

void mobile_scale(int action)
{
    if (action==UPSCALE) {
        ui.scale_open=!ui.scale_open;
        mobile_size();
        if (ui.scale_open) {
            Point offset={0,518};
            A2(void,ui.scroll,"setContentOffset:animated:",Point,offset,bool,true);
        }
    } else if (!active && action==SCALE_USE && matches()) {
        // Replace the one matching path. The current time of day, duration,
        // fit and every other use of that video remain untouched.
        char **path=&ui.draft.plan.paths[ui.row];
        free(*path);
        *path=ready->work.path;
        ready->work.path=nullptr;
        discard(ready);
        ready=nullptr;
        notice="Копия выбрана для этого шага. Запустите обновлённый список.";
        mobile_refresh(ui.row);
    } else if (!active && (action==SCALE_START || action==SCALE_DETAIL || action==SCALE_TARGET)) {
        discard(ready);
        ready=nullptr;
        notice=nullptr;
        if (action==SCALE_START && selected() && ui.active) {
            Copy *job=calloc(1,sizeof(*job));
            if (!job || !(job->source=strdup(ui.draft.plan.paths[ui.row]))) {
                discard(job);
                notice="Недостаточно памяти для создания копии.";
            } else {
                job->row=ui.row;
                job->work.input=job->source;
                job->work.target=(WdScaleTarget)A0(long,ui.controls[SCALE_TARGET],"selectedSegmentIndex");
                job->work.detail=(WdDetail)A0(long,ui.controls[SCALE_DETAIL],"selectedSegmentIndex");
                active=job;
                progress((void *)++token);
                dispatch_async_f(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW,0),job,encode);
            }
        }
    }
    mobile_scale_update();
}
