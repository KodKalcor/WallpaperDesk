#include "library.h"
#include <stdio.h>
#include <stdlib.h>
#include <shlwapi.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"Line %d: %s\n",__LINE__,#test); return 1; } } while (0)
static int compare(const void *p,const void *q)
{
    int64_t a=*(const int64_t *)p,b=*(const int64_t *)q;
    return (a>b)-(a<b);
}
// Hold the worker's queue locally so intermediate edits cannot finish
// between clicks. This exercises the real list actions without a window.
static Task *take(Library *ui)
{
    Task *job=ui->worker.first;
    if (job) {
        ui->worker.first=job->next;
        if (!job->next) ui->worker.last=nullptr;
        job->next=nullptr;
    }
    return job;
}

static int queued_start(void)
{
    static Library ui;
    ui.playlists=true;
    ui.list.info=(WdListInfo){.id=42,.revision=3,.count=1};
    ui.status.topology=9;
    ui.index=2;
    InitializeCriticalSection(&ui.worker.lock);
    ui.worker.event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    CHECK(ui.worker.event);
    ui_lists_action(&ui,UI_LIST_MODE+WD_SHUFFLE);
    ui_lists_action(&ui,UI_LIST_MODE+WD_LOOP);
    ui_lists_action(&ui,UI_LIST_MODE+WD_ORDER_COUNT+WD_ON_SIGNIN-1);
    ui_lists_action(&ui,UI_LIST_PLAY);
    ui_lists_action(&ui,UI_LIST_PLAY);
    ui.index=0;
    ui.status.topology=10;
    Task *job=take(&ui);
    CHECK(job && job->type==JOB_LIST_SAVE && !ui.worker.first);
    CHECK(job->list->info.mode==WD_SHUFFLE && job->list->info.revision==3);
    job->list->info.revision++;
    ui_lists_received(&ui,job);
    wd_dispose(job);
    job=take(&ui);
    CHECK(job && job->type==JOB_LIST_SAVE && !ui.worker.first);
    CHECK(job->list->info.trigger==WD_ON_SIGNIN && job->list->info.revision==4);
    job->list->info.revision++;
    ui_lists_received(&ui,job);
    wd_dispose(job);
    job=take(&ui);
    CHECK(job && job->type==JOB_COMMAND && job->command.op==WD_PLAY_LIST);
    CHECK(job->command.asset.id==42 && job->command.index==2 && job->command.topology==9);
    CHECK(!ui.worker.first && !ui.list_busy && ui.list.info.revision==5);
    wd_dispose(job);

    ui_lists_action(&ui,UI_LIST_MODE+WD_LOOP);
    ui_lists_action(&ui,UI_LIST_PLAY);
    ui_lists_action(&ui,UI_LIST_STOP);
    job=take(&ui);
    CHECK(job && job->type==JOB_LIST_SAVE);
    ui_lists_received(&ui,job);
    wd_dispose(job);
    job=take(&ui);
    CHECK(job && job->type==JOB_COMMAND && job->command.op==WD_STOP_LIST && !ui.worker.first);
    wd_dispose(job);
    ui_lists_load(&ui,42);
    ui_lists_action(&ui,UI_LIST_PLAY);
    job=take(&ui);
    CHECK(job && job->type==JOB_LIST_OPEN);
    job->list->info=(WdListInfo){.id=99,.count=1};
    ui_lists_received(&ui,job);
    wd_dispose(job);
    CHECK(!ui.worker.first && ui.play_after_edit.op==WD_STATUS);
    CloseHandle(ui.worker.event);
    DeleteCriticalSection(&ui.worker.lock);
    puts("Play follows the last saved mode and preserves its display, cancellation and playlist identity");
    return 0;
}

static int scale_sizes(void)
{
    static Library ui;
    WdItem clip={.id=73,.kind=WD_VIDEO,.width=640,.height=360,.duration=12*WD_SECOND,.fps1000=30000};
    ui.library=(WdCatalog){.items=&clip,.count=1};
    ui.fit=WD_COVER;
    ui.status.count=3;
    WdScreen *s=ui.status.screen;
    s[0].bounds=(WdRect){-1920,0,1920,1080};
    s[1].bounds=(WdRect){0,0,1920,1080};
    s[2].bounds=(WdRect){1920,0,3840,2160};
    ui_scale_open(&ui,&clip);
    CHECK(ui.scale.visible && !ui.scale.thread && ui.scale.target==WD_SCALE_FHD);
    ui_scale_leave(&ui);
    s[0].members=3;
    s[0].layout=WD_SPAN;
    ui_scale_open(&ui,&clip);
    CHECK(ui.scale.target==WD_SCALE_UHD);
    ui_scale_leave(&ui);
    s[0].layout=WD_DUPLICATE;
    ui_scale_open(&ui,&clip);
    CHECK(ui.scale.target==WD_SCALE_FHD);
    ui_scale_leave(&ui);
    s[0].members=7;
    ui_scale_open(&ui,&clip);
    CHECK(ui.scale.target==WD_SCALE_UHD);
    ui_scale_leave(&ui);
    s[0].members=3;
    s[0].layout=WD_SPAN;
    ui.playlists=true;
    ui.list.info=(WdListInfo){.id=7,.revision=2,.count=1};
    ui.list.steps[0]=(WdStep){clip.id,15,0,WD_CONTAIN};
    ui_scale_open(&ui,nullptr);
    CHECK(ui.scale.target==WD_SCALE_FHD && ui.scale.fit==WD_CONTAIN && ui.scale.playlist==7);
    ui_scale_leave(&ui);
    clip.duration=1800*WD_SECOND;
    ui_scale_open(&ui,&clip);
    CHECK(ui.scale.target==WD_SCALE_QHD && !ui_scale_choice(&ui,&clip).copy_fits);
    CHECK(!ui.scale.manual_size && !ui.scale.thread && !ui.scale.playlist);
    ui_scale_action(&ui,UI_SCALE_SIZE+WD_SCALE_UHD);
    CHECK(ui.scale.manual_size && ui.scale.target==WD_SCALE_UHD);
    ui_scale_action(&ui,UI_SCALE_SAVE_AS);
    CHECK(!ui.scale.thread && ui.scale.error==WD_E_TOO_BIG);
    ui_scale_action(&ui,UI_SCALE_SIZE+WD_SCALE_HD);
    ui_scale_leave(&ui);
    ui.index=2;
    ui_scale_open(&ui,&clip);
    CHECK(ui.scale.target==WD_SCALE_HD && ui.scale.error==S_OK);
    ui_scale_leave(&ui);
    clip.id++;
    clip.duration=WD_SCALE_MAX_TIME+1;
    ui_scale_open(&ui,&clip);
    CHECK(!ui.scale.manual_size && ui_scale_choice(&ui,&clip).target==WD_SCALE_COUNT);
    ui_scale_action(&ui,UI_SCALE_START);
    CHECK(!ui.scale.thread && ui.scale.error==WD_E_TOO_BIG);
    CHECK(wd_scale_reserve(2000000,WD_SCALE_MAX_TIME)==990275000);
    CHECK(wd_scale_reserve(2000000,0)==UINT64_MAX);
    CHECK(wd_scale_reserve(60000000,INT64_MAX)==UINT64_MAX);
    CHECK(wd_scale_reserve(60000000,570*WD_SECOND-1)<=WD_SCALE_MAX_BYTES);
    CHECK(wd_scale_reserve(60000000,570*WD_SECOND)>WD_SCALE_MAX_BYTES);
    ui_scale_leave(&ui);
    return 0;
}

int wmain(void)
{
    enum { count=10000,samples=200 };
    static Library ui;
    wd_initialize();
    CHECK(!queued_start());
    CHECK(!scale_sizes());
    ui.active=-1;
    ui.library.count=count;
    ui.visible=calloc(count,sizeof(*ui.visible));
    ui.library.items=calloc(count,sizeof(*ui.library.items));
    CHECK(ui.visible && ui.library.items);
    for (int i=0;i<count;i++) {
        WCHAR path[128];
        swprintf(path,WD_LEN(path),L"C:\\Обои\\%ls %05d.%ls",i%2 ? L"Море" : L"Долина",i,
                 i%3 ? L"jpg" : L"mp4");
        ui.library.items[i]=(WdItem){.id=count-i,.path=_wcsdup(path),.favorite=i%5==1,
            .kind=i%3 ? WD_PHOTO : WD_VIDEO,.missing=i%7==3};
        CHECK(ui.library.items[i].path);
    }
    wd_sort(&ui);
    CHECK(ui.count==count && wd_selected(&ui)->id==count);
    wd_choose(&ui,77);
    CHECK(ui.selected==count-77);
    ui.order=1;
    wcscpy(ui.query,L"мОрЕ");
    wd_sort(&ui);
    CHECK(ui.count==count/2 && ui.selected==count-77 && ui.visible[0]->id==count-1);
    WdItem **index=ui.alphabetical;
    CHECK(index && ui.library.items[0].id==count);
    wcscpy(ui.query,L"ДолИНА");
    wd_sort(&ui);
    CHECK(ui.alphabetical==index && ui.count==count/2 && ui.visible[0]->id==count);
    wcscpy(ui.query,L"мОрЕ");
    ui.kind=1;
    ui.access=2;
    ui.favorites=true;
    wd_sort(&ui);
    for (int i=0;i<ui.count;i++) {
        const WdItem *v=ui.visible[i];
        CHECK(v->favorite && v->missing && v->kind==WD_PHOTO && wd_find_item(&ui,v->id)==v);
    }
    CHECK(ui.count==95 || ui.count==96);
    wcscpy(ui.query,L"нет совпадений");
    wd_sort(&ui);
    CHECK(ui.count==0 && !wd_selected(&ui));
    ui.order=ui.access=ui.kind=ui.favorites=0;
    int64_t times[samples];
    for (int n=0;n<samples;n++) {
        wcscpy(ui.query,n%2 ? L"долина" : L"МоРЕ");
        int64_t start=wd_clock();
        wd_sort(&ui);
        times[n]=wd_clock()-start;
        CHECK(ui.count==5000);
    }
    qsort(times,samples,sizeof(*times),compare);
    printf("Filter 10000 entries, n=%d median=%.3f ms p95=%.3f p99=%.3f\n",
           samples,times[99]/1e4,times[189]/1e4,times[197]/1e4);
    free(ui.alphabetical);
    ui.alphabetical=nullptr;
    wd_catalog_free(&ui.library);
    WdItem entry={.id=1};
    ui.library=(WdCatalog){.items=&entry,.count=1};
    const WCHAR *pairs[][2]={{L"Зелёный.jpg",L"Ён"},{L"οικοΣ",L"ος"},
        {L"İzmir",L"izmir"},{L"Été",L"e\u0301"},{L"🌊.jpg",L"🌊."},{L"日曜日.png",L"曜日"}};
    for (size_t i=0;i<WD_LEN(pairs);i++) {
        entry.path=(WCHAR *)pairs[i][0];
        wcscpy(ui.query,pairs[i][1]);
        wd_sort(&ui);
        CHECK(ui.count==(StrStrIW(entry.path,ui.query)!=nullptr));
    }
    free(ui.visible);
    return 0;
}
