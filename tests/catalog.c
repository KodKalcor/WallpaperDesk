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
int wmain(void)
{
    enum { count=10000,samples=200 };
    static Library ui;
    wd_initialize();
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
