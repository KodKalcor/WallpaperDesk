#include "store_internal.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"restore:%d %s (win32 %lu)\n", \
    __LINE__,#test,GetLastError()); return 1; } } while (0)

// These are file identity fixtures. tests/gui.c exercises the same relationship
// with actual encoded video, a restarted library and the accessible buttons.
static bool fixture(const WCHAR *dir,WdSource *s,const WCHAR *name)
{
    if (!wd_join(s->path,WD_PATH,dir,name)) return false;
    HANDLE h=CreateFileW(s->path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) return false;
    DWORD size=(DWORD)wcslen(name)*sizeof(WCHAR),written=0;
    bool ok=WriteFile(h,name,size,&written,nullptr) && written==size;
    CloseHandle(h);
    if (!ok) return false;
    h=wd_open_source(s->path,&s->stamp,nullptr);
    if (h==INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    s->kind=WD_VIDEO;
    s->width=640;
    s->height=360;
    s->duration=12*WD_SECOND;
    s->fps1000=24000;
    return true;
}

static int64_t parent(WdStore *db,int64_t id)
{
    WdCatalog c={};
    if (wd_store_catalog(db,&c)!=S_OK) return -1;
    int64_t result=-1;
    for (int i=0;i<c.count;i++) if (c.items[i].id==id) result=c.items[i].original;
    wd_catalog_free(&c);
    return result;
}

int wmain(void)
{
    wd_initialize();
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    static WCHAR dir[WD_PATH],path[WD_PATH],moved[WD_PATH];
    WCHAR leaf[64];
    swprintf(leaf,WD_LEN(leaf),L"restore-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(GetFullPathNameW(L".",WD_PATH,dir,nullptr) && wd_join(dir,WD_PATH,dir,leaf));
    CHECK(CreateDirectoryW(dir,nullptr) && SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    WdStore *db=wd_store_open(),*other=wd_store_open();
    WdSource *files=calloc(6,sizeof(*files));
    WdPoster *p=calloc(1,sizeof(*p));
    CHECK(db && other && files && p);
    p->size=1;
    WdSource *a=files,*b=files+1,*c=files+2,*d=files+3,*e=files+4,*f=files+5;
    CHECK(fixture(dir,a,L"Оригинал.mp4") && fixture(dir,b,L"Копия.mp4") &&
          fixture(dir,c,L"Вторая копия.mp4") && fixture(dir,d,L"Вручную.mp4") &&
          fixture(dir,e,L"Копия копии.mp4") && fixture(dir,f,L"Перенос.mp4"));
    CHECK(wd_store_add(db,a,p,0)==S_OK && wd_store_add(db,d,p,0)==S_OK);
    CHECK(wd_store_add_render(db,b,p,a->id,&a->stamp)==S_OK);
    CHECK(wd_store_add_render(db,c,p,a->id,&a->stamp)==S_OK);
    CHECK(wd_store_add_render(db,e,p,b->id,&b->stamp)==S_OK);
    CHECK(parent(other,b->id)==a->id && parent(db,e->id)==b->id && !parent(db,a->id));
    // Re-importing a duplicate must not reassign the source, even if a
    // different input is valid. A stale input stamp never creates a link.
    CHECK(wd_store_add_render(other,c,p,d->id,&d->stamp)==WD_E_DUPLICATE);
    CHECK(parent(db,c->id)==a->id);
    WdStamp stale=a->stamp;
    stale.modified++;
    CHECK(wd_store_add_render(db,f,p,a->id,&stale)==S_OK && !parent(other,f->id));
    CHECK(sqlite3_exec(db,"UPDATE catalog SET original=id",nullptr,nullptr,nullptr)==SQLITE_CONSTRAINT);
    CHECK(wd_store_favorite(other,a->id,true)==S_OK && parent(db,b->id)==a->id);
    WdPlaylist list={.info={.name=L"Шаги с копиями",.mode=WD_DAILY,.count=3},
        .steps={{b->id,0,45,WD_CENTER},{b->id,37,600,WD_CONTAIN},{c->id,16,1300,WD_STRETCH}}};
    CHECK(wd_list_save(db,&list)==S_OK);
    int64_t id=list.info.id;
    WdPlaylist latest=list;
    latest.steps[1].seconds=53;
    CHECK(wd_list_save(other,&latest)==S_OK);
    CHECK(wd_list_restore(db,&list,1,a->id)==WD_E_STALE);
    CHECK(wd_list_load(db,id,&list)==S_OK && list.info.revision==latest.info.revision &&
          list.steps[1].seconds==53 && list.steps[1].asset==b->id);
    CHECK(wd_list_restore(db,&list,3,a->id)==E_INVALIDARG);
    CHECK(wd_list_restore(db,&list,0,d->id)==WD_E_STALE);
    HANDLE lock=CreateFileW(a->path,GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(lock!=INVALID_HANDLE_VALUE && wd_list_restore(db,&list,1,a->id)==WD_E_BUSY);
    CloseHandle(lock);
    CHECK(wd_join(moved,WD_PATH,dir,L"Архив.mp4") && MoveFileW(a->path,moved));
    CHECK(wd_list_restore(db,&list,1,a->id)==WD_E_MOVED);
    CHECK(CopyFileW(moved,a->path,TRUE));
    CHECK(wd_list_restore(db,&list,1,a->id)==WD_E_MOVED);
    CHECK(DeleteFileW(a->path) && MoveFileW(moved,a->path));
    CHECK(wd_list_load(other,id,&latest)==S_OK && latest.info.revision==list.info.revision &&
          latest.steps[1].asset==b->id);
    // A vanished output should still allow an explicit return to the input.
    CHECK(wd_join(moved,WD_PATH,dir,L"Старая копия.mp4") && MoveFileW(b->path,moved));
    CHECK(wd_list_restore(db,&list,1,a->id)==S_OK && MoveFileW(moved,b->path));
    CHECK(wd_list_load(other,id,&latest)==S_OK && latest.info.revision==list.info.revision+1 &&
          latest.info.mode==WD_DAILY && latest.info.count==3 && latest.steps[1].asset==a->id &&
          latest.steps[1].seconds==53 && latest.steps[1].minute==600 && latest.steps[1].fit==WD_CONTAIN &&
          latest.steps[0].asset==b->id && latest.steps[2].asset==c->id);
    CHECK(wd_list_restore(db,&list,1,a->id)==WD_E_STALE);
    CHECK(wd_store_delete(db,a->id)==WD_E_ACTIVE && parent(other,b->id)==a->id);
    latest.steps[1].asset=e->id;
    CHECK(wd_list_save(other,&latest)==S_OK && wd_list_restore(db,&latest,1,b->id)==S_OK);
    CHECK(wd_list_load(db,id,&list)==S_OK && list.steps[1].asset==b->id);
    // Relinking to the very same file keeps both directions, replacing it
    // with an unrelated movie under that ID breaks both.
    CHECK(wd_store_add(db,b,p,b->id)==S_OK && parent(db,b->id)==a->id && parent(db,e->id)==b->id);
    CHECK(wd_store_delete(other,f->id)==S_OK && wd_store_add(db,f,p,b->id)==S_OK);
    CHECK(!parent(other,b->id) && !parent(other,e->id) && parent(other,c->id)==a->id);
    CHECK(wd_list_restore(db,&list,0,a->id)==WD_E_STALE);
    CHECK(wd_store_delete(db,a->id)==S_OK && !parent(other,c->id));
    CHECK(wd_list_restore(db,&list,2,a->id)==WD_E_MOVED);
    CHECK(wd_list_load(db,id,&latest)==S_OK && latest.steps[2].asset==c->id &&
          latest.info.revision==list.info.revision && wd_store_check(db,10));
    wd_store_close(other);
    wd_store_close(db);
    for (int i=0;i<6;i++) CHECK(DeleteFileW(files[i].path));
    CHECK(wd_data(path,L"library.db") && DeleteFileW(path) && RemoveDirectoryW(dir));
    free(p);
    free(files);
    CoUninitialize();
    puts("Verified render origin, isolated step, rollback, duplicates, lock, substitution, relink and delete OK");
    return 0;
}
