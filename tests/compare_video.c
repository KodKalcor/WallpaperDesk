// tools/test-clock.ps1 supplies an isolated library and videos with two
// rows of frame IDs. Check both panels after seeking and rotating.
#include "scale_job.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"preview:%d %s\n",__LINE__,#test); goto cleanup; } } while (0)

static int read_number(const WdComparison *pair,int panel,int row,int angle)
{
    int number=0;
    for (int bit=0;bit<10;bit++) {
        int x=32+bit*64,y=row ? 270 : 90;
        int offset=angle==90 ? 360*(639-x)+y : angle==180 ? 640*(359-y)+639-x :
                   angle==270 ? 360*x+359-y : 640*y+x;
        uint32_t color=pair->pixels[panel][offset];
        if ((color>>24)!=255) return -1;
        if ((color&255)>210) number|=1<<bit;
        else if ((color&255)>45) return -1;
    }
    if (!number) return -2;
    return (number&513)==512 ? (number>>1)&255 : -1;
}

int wmain(int argc,WCHAR **argv)
{
    bool timed=argc==6 && !wcscmp(argv[2],L"--time");
    if ((!timed && argc!=4) || !GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)) return 2;
    int64_t id=_wtoi64(argv[1]);
    int row=timed ? 0 : _wtoi(argv[2]),angle=timed ? 0 : _wtoi(argv[3]);
    if (id<=0 || row<0 || row>1 || angle<0 || angle>270 || angle%90) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    int result=1;
    WdStore *db=wd_store_open();
    WdCatalog before={},after={};
    WdScaleWork *w=calloc(1,sizeof(*w));
    WdComparison *pair=malloc(sizeof(*pair));
    CHECK(db && w && pair && SUCCEEDED(wd_store_catalog(db,&before)));
    w->source=id;
    w->pair=pair;
    w->target=WD_SCALE_DOUBLE;
    w->sample=100;
    CHECK(wd_scale_run(w,db)==E_INVALIDARG);
    w->sample=50;
    w->destination[0]=L'X';
    CHECK(wd_scale_run(w,db)==E_INVALIDARG);
    w->destination[0]=0;
    w->cancel=1;
    CHECK(wd_scale_run(w,db)==HRESULT_FROM_WIN32(ERROR_CANCELLED));
    w->cancel=0;
    uint64_t started=GetTickCount64();
    for (int i=0;i<3;i++) {
        w->detail=(WdDetail)i;
        w->sample=15+i*35;
        w->frames=0;
        HRESULT hr=wd_scale_run(w,db);
        if (FAILED(hr)) fprintf(stderr,"sample %u result %08lx\n",w->sample,(DWORD)hr);
        CHECK(SUCCEEDED(hr) && w->frames==1 && !w->cached && !w->destination[0] && !w->output);
        if (timed) {
            int expected=_wtoi(argv[3+i]);
            if (abs((int)w->sample_ms-expected)>1)
                fprintf(stderr,"sample %u expected %d ms got %u ms\n",w->sample,expected,w->sample_ms);
            CHECK(abs((int)w->sample_ms-expected)<=1);
            continue;
        }
        CHECK(pair->width==(angle%180 ? 360 : 640) && pair->height==(angle%180 ? 640 : 360));
        int expected=(int)(250*w->sample/100);
        for (int j=0;j<2;j++) {
            int actual=read_number(pair,j,row,angle);
            if (actual!=expected) fprintf(stderr,"sample %u at %u ms panel %d expected %d got %d\n",
                                          w->sample,w->sample_ms,j,expected,actual);
            CHECK(actual==expected && read_number(pair,j,1-row,angle)==-2);
        }
        CHECK(abs((int)w->sample_ms-expected*40)<=1);
    }
    CHECK(SUCCEEDED(wd_store_catalog(db,&after)) && before.count==after.count);
    if (timed) puts("Variable-rate preview at 15, 50 and 85 percent OK");
    else printf("Preview row %d angle %d: both panels at 15, 50 and 85 percent OK (%llu ms total)\n",
                row,angle,(unsigned long long)(GetTickCount64()-started));
    result=0;
cleanup:
    free(pair);
    free(w);
    wd_catalog_free(&before);
    wd_catalog_free(&after);
    if (db) wd_store_close(db);
    CoUninitialize();
    return result;
}
