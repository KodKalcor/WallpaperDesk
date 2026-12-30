#include "updates.h"
#include "native.h"
#include "release.h"
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <time.h>

static struct {
    dispatch_source_t timer;
    WdShowUpdate notify;
    WdRelease job;
    WdReleaseAction operation;
    WdUpdateMode mode;
    int64_t checked;
    unsigned expected;
    bool initialized,active,working,confirming;
} updates;

static void start(WdReleaseAction action);

static const char *description(void)
{
    if (updates.mode==WD_UPDATE_MANUAL)
        return "Запрос к GitHub выполняется только по кнопке «Проверить сейчас».";
#ifdef WD_IOS
    if (updates.mode==WD_UPDATE_AUTO)
        return "Проверять раз в 6 часов и загружать проект Xcode автоматически. Экспорт — по запросу.";
    return "Проверять раз в 6 часов. Спрашивать перед скачиванием и экспортом проекта Xcode.";
#else
    if (updates.mode==WD_UPDATE_AUTO)
        return "Проверять раз в 6 часов и загружать с GitHub автоматически. Установку подтвердите отдельно.";
    return "Проверять раз в 6 часов. Спрашивать перед скачиванием и установкой.";
#endif
}

static void show(const char *verified)
{
    if (!updates.active || !updates.notify) return;
    WdUpdateView view={.mode=updates.mode,.busy=updates.working,.confirming=updates.confirming,
        .description=description(),.action="Проверить сейчас",.accept="Подтвердить"};
    WdRelease *job=&updates.job;
    if (updates.working) {
        view.action="Отменить";
        if (atomic_load(&job->cancel)) snprintf(view.status,sizeof(view.status),"Отменяем операцию…");
        else if (updates.operation==WD_RELEASE_GET && updates.expected)
            snprintf(view.status,sizeof(view.status),"Загрузка обновления   ·   %u %%   ·   %.2f МБ",
                     (unsigned)((uint64_t)atomic_load(&job->received)*100/updates.expected),updates.expected/1e6);
        else snprintf(view.status,sizeof(view.status),"%s",updates.operation==WD_RELEASE_CHECK ?
            "Проверяем подписанный каталог…" : "Проверяем размер и SHA-256 файла…");
    } else if (job->state==WD_RELEASE_OFFER || job->state==WD_RELEASE_READY) {
        bool get=job->state==WD_RELEASE_OFFER;
        view.available=true;
#ifdef WD_IOS
        view.action=get ? "Скачать проект…" : "Экспортировать…";
        view.accept=get ? "Да, скачать" : "Да, экспортировать";
        const char *next="Сохранить проверенный проект в «Файлы»? Для сборки нужен Xcode на Mac.";
#else
        view.action=get ? "Скачать…" : "Открыть архив…";
        view.accept=get ? "Да, скачать" : "Да, открыть";
        const char *next="Открыть архив? Закройте WallpaperDesk и замените приложение в Finder.";
#endif
        const char *question=get ? "Скачать файл с GitHub? После проверки потребуется ещё одно подтверждение." : next;
        snprintf(view.status,sizeof(view.status),"WallpaperDesk %s   ·   %.2f МБ\n%s\n%s",
                 job->package.version,job->package.size/1e6,job->package.name,
                 updates.confirming ? question : wd_release_message(job->state));
    } else snprintf(view.status,sizeof(view.status),"%s",wd_release_message(job->state));
    updates.notify(&view,verified);
}

void wd_updates_refresh(void)
{
    show(nullptr);
}

static void schedule(void)
{
    if (!updates.timer) return;
    dispatch_time_t next=DISPATCH_TIME_FOREVER;
    int64_t now=time(nullptr);
    if (updates.active) {
        if (updates.working) {
            if (updates.operation==WD_RELEASE_GET)
                next=dispatch_time(DISPATCH_TIME_NOW,180*NSEC_PER_MSEC);
        } else if (updates.mode!=WD_UPDATE_MANUAL && now>0 &&
                   updates.job.state!=WD_RELEASE_OFFER && updates.job.state!=WD_RELEASE_READY) {
            int64_t seconds=wd_release_due(updates.mode,updates.checked,now) ? 20 :
                WD_CHECK_INTERVAL-(now-updates.checked);
            next=dispatch_time(DISPATCH_TIME_NOW,seconds*1000*NSEC_PER_MSEC);
        }
    }
    dispatch_source_set_timer(updates.timer,next,DISPATCH_TIME_FOREVER,20*NSEC_PER_MSEC);
}

static void complete(void *context)
{
    (void)context;
    Obj pool=NEW("NSAutoreleasePool");
    WdRelease *job=&updates.job;
    updates.working=false;
    bool cancelled=atomic_load(&job->cancel) || !updates.active;
    if (updates.operation==WD_RELEASE_CHECK && !cancelled) {
        updates.checked=time(nullptr);
        A2(void,GET(CLS("NSUserDefaults"),"standardUserDefaults"),"setInteger:forKey:",
           long,updates.checked,Obj,wd_string("updateChecked"));
    }
    bool open=job->state==WD_RELEASE_VERIFIED && !cancelled;
    if (job->state==WD_RELEASE_VERIFIED) job->state=WD_RELEASE_READY;
    if (cancelled && job->state!=WD_RELEASE_READY) job->state=WD_RELEASE_CANCELLED;
    if (!cancelled && updates.operation==WD_RELEASE_CHECK && job->state==WD_RELEASE_OFFER &&
        updates.mode==WD_UPDATE_AUTO) start(WD_RELEASE_GET);
    else {
        schedule();
        show(open ? job->path : nullptr);
    }
    wd_drop(pool);
}

static void work(void *context)
{
    (void)context;
    Obj pool=NEW("NSAutoreleasePool");
    wd_release_run(&updates.job,updates.operation);
    wd_drop(pool);
    dispatch_async_f(dispatch_get_main_queue(),nullptr,complete);
}

static void start(WdReleaseAction action)
{
    if (!updates.active || updates.working) return;
    updates.working=true;
    updates.confirming=false;
    updates.operation=action;
    updates.expected=updates.job.package.size;
    atomic_store(&updates.job.cancel,false);
    atomic_store(&updates.job.received,0);
    schedule();
    show(nullptr);
    dispatch_async_f(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT,0),nullptr,work);
}

static void wake(void *context)
{
    (void)context;
    if (!updates.active) return;
    Obj pool=NEW("NSAutoreleasePool");
    if (!updates.working && updates.job.state!=WD_RELEASE_OFFER && updates.job.state!=WD_RELEASE_READY &&
        wd_release_due(updates.mode,updates.checked,time(nullptr))) start(WD_RELEASE_CHECK);
    else {
        if (updates.working) show(nullptr);
        schedule();
    }
    wd_drop(pool);
}

void wd_updates_active(bool active,WdShowUpdate notify)
{
    if (!active && !updates.initialized) return;
    if (!updates.initialized) {
        Obj prefs=GET(CLS("NSUserDefaults"),"standardUserDefaults");
        long mode=A1(long,prefs,"integerForKey:",Obj,wd_string("updateMode"));
        updates.mode=mode>=0 && mode<WD_UPDATE_COUNT ? (WdUpdateMode)mode : WD_UPDATE_ASK;
        updates.checked=A1(long,prefs,"integerForKey:",Obj,wd_string("updateChecked"));
        updates.timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
        if (updates.timer) {
            dispatch_source_set_event_handler_f(updates.timer,wake);
            dispatch_resume(updates.timer);
        }
        updates.initialized=true;
    }
    updates.active=active;
    updates.notify=active ? notify : nullptr;
    if (!active) {
        updates.confirming=false;
        if (updates.working) atomic_store(&updates.job.cancel,true);
    }
    schedule();
    show(nullptr);
}

void wd_updates_mode(long mode)
{
    if (!updates.active || updates.working || updates.confirming || mode<0 || mode>=WD_UPDATE_COUNT) return;
    updates.mode=(WdUpdateMode)mode;
    A2(void,GET(CLS("NSUserDefaults"),"standardUserDefaults"),"setInteger:forKey:",long,mode,
       Obj,wd_string("updateMode"));
    schedule();
    show(nullptr);
}

void wd_updates_hide(void)
{
    if (updates.confirming) {
        updates.confirming=false;
        show(nullptr);
    }
}

void wd_updates_click(WdNoticeAction action)
{
    if (!updates.active) return;
    WdRelease *job=&updates.job;
    if (updates.working) {
        if (action==WD_NOTICE_ACTION) {
            atomic_store(&job->cancel,true);
            show(nullptr);
        }
        return;
    }
    bool offer=job->state==WD_RELEASE_OFFER;
    bool available=offer || job->state==WD_RELEASE_READY;
    if (updates.confirming) {
        if (action==WD_NOTICE_ACCEPT && available) start(offer ? WD_RELEASE_GET : WD_RELEASE_VERIFY);
        else wd_updates_hide();
    } else if (action==WD_NOTICE_ACTION) {
        if (!available) start(WD_RELEASE_CHECK);
        else {
            updates.confirming=true;
            show(nullptr);
        }
    } else if (action==WD_NOTICE_LATER && available) {
        wd_release_clear(job,false);
        schedule();
        show(nullptr);
    }
}
