#include "store.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s\n",__FILE__,__LINE__,#test); return 1; } } while (0)
int wmain(void)
{
    wd_initialize();
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    WCHAR dir[WD_PATH],path[WD_PATH];
    CHECK(GetFullPathNameW(L".",WD_PATH,dir,nullptr));
    WCHAR name[64];
    swprintf(name,WD_LEN(name),L"db-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(wd_join(dir,WD_PATH,dir,name) && CreateDirectoryW(dir,nullptr));
    CHECK(SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    WdStore *db=wd_store_open(),*other=wd_store_open();
    CHECK(db && other);
    WdImage pixels={},thumb={};
    WdSource *s=calloc(1,sizeof(*s)),*r=calloc(1,sizeof(*r));
    WdPoster *p=calloc(1,sizeof(*p));
    CHECK(s && p && r && wd_image_new(&pixels,160,90,RGB(227,19,182)));
    CHECK(SUCCEEDED(wd_poster_write(&pixels,p)));
    CHECK(wd_join(s->path,WD_PATH,dir,L"весна 🏔.png"));
    CHECK(SUCCEEDED(wd_image_save(&pixels,s->path)));
    HANDLE file;
    CHECK(wd_source_file(s,&file)==S_OK);
    CloseHandle(file);
    s->width=160;
    s->height=90;
    CHECK(wd_store_add(db,s,p,0)==S_OK && s->id==1);
    CHECK(wd_store_add(other,s,p,0)==WD_E_DUPLICATE && s->id==1);
    CHECK(wd_store_get(other,s->id,r)==S_OK && !wcscmp(r->path,s->path) && !wd_changed(r));
    CHECK(wd_store_poster(db,s->id,&thumb)==S_OK && thumb.w==160 && thumb.h==90);
    CHECK(wd_store_favorite(db,1,true)==S_OK);
    CHECK(wd_store_next(other,1,true)==1);
    CHECK(wd_store_assign(other,L"display-A",(WdAssignment){1,WD_CONTAIN,0x765432})==S_OK);
    CHECK(wd_store_delete(db,1)==WD_E_ACTIVE);
    CHECK(wd_store_assignment(db,L"DISPLAY-a").id==1 && wd_store_assignment(db,L"b").id==0);
    WdSettings options=wd_defaults();
    CHECK(wd_store_prefs(db).gpu==WD_GPU_DISPLAY);
    options.gpu=WD_GPU_SPEED;
    options.fps=24;
    CHECK(wd_store_settings(db,options)==S_OK);
    options.gpu=(WdGpuMode)3;
    CHECK(FAILED(wd_store_settings(other,options)));
    options.gpu=WD_GPU_POWER;
    options.fps=11;
    CHECK(FAILED(wd_store_settings(other,options)));
    wd_store_close(other);
    wd_store_close(db);
    db=wd_store_open();
    CHECK(db && wd_store_prefs(db).fps==24 && wd_store_prefs(db).gpu==WD_GPU_SPEED);
    CHECK(wd_store_assignment(db,L"display-a").matte==0x765432);
    WdCatalog list;
    CHECK(wd_store_catalog(db,&list)==S_OK && list.count==1 && list.items[0].favorite);
    CHECK(!wcscmp(s->path,list.items[0].path));
    wd_catalog_free(&list);
    CHECK(wd_store_assign(db,L"display-A",(WdAssignment){})==S_OK);
    CHECK(wd_store_delete(db,1)==S_OK && !wd_changed(s));
    wd_store_close(db);
    CHECK(DeleteFileW(s->path));
    CHECK(wd_data(path,L"library.db") && DeleteFileW(path));
    CHECK(RemoveDirectoryW(dir));
    wd_image_free(&pixels);
    wd_image_free(&thumb);
    free(s);
    free(r);
    free(p);
    CoUninitialize();
    puts("catalog OK");
    return 0;
}
