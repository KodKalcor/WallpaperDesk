#include "store_internal.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>

// Only run these checks during a schema change. Opening an up-to-date library
// must not read the entire poster table or create any snapshot files.
static bool one_value(sqlite3 *db,const char *sql,int expected)
{
    sqlite3_stmt *q=nullptr;
    bool ok=sqlite3_prepare_v2(db,sql,-1,&q,nullptr)==SQLITE_OK &&
            sqlite3_step(q)==SQLITE_ROW && sqlite3_column_int(q,0)==expected &&
            sqlite3_step(q)==SQLITE_DONE;
    sqlite3_finalize(q);
    return ok;
}

bool wd_store_check(WdStore *db,int version)
{
    return one_value(db,"PRAGMA user_version",version) &&
           one_value(db,"SELECT count(*) FROM settings WHERE id=1",1) &&
           one_value(db,"SELECT count(*) FROM pragma_quick_check(1) WHERE quick_check='ok'",1) &&
           one_value(db,"SELECT EXISTS(SELECT 1 FROM pragma_foreign_key_check)",0);
}

static bool copy_library(sqlite3 *writer,const WCHAR *path,int version)
{
    sqlite3 *source=nullptr,*target=nullptr;
    bool ok=false;
    // The writer holds BEGIN IMMEDIATE. Use a second connection for a stable
    // read of committed pages, including any still in the WAL.
    const char *name=sqlite3_db_filename(writer,"main");
    if (!name || sqlite3_open_v2(name,&source,SQLITE_OPEN_READONLY,nullptr)!=SQLITE_OK ||
        sqlite3_open16(path,&target)!=SQLITE_OK) goto done;
    wd_store_configure(source);
    wd_store_configure(target);
    sqlite3_backup *job=sqlite3_backup_init(target,"main",source,"main");
    if (!job) goto done;
    int rc=sqlite3_backup_step(job,-1);
    if (sqlite3_backup_finish(job)!=SQLITE_OK || rc!=SQLITE_DONE) goto done;
    // Publish a standalone database. Recovery must not depend on a sidecar.
    if (sqlite3_exec(target,"PRAGMA journal_mode=DELETE",nullptr,nullptr,nullptr)!=SQLITE_OK) goto done;
    if (sqlite3_close(target)!=SQLITE_OK) goto done;
    target=nullptr;
    if (sqlite3_open16(path,&target)!=SQLITE_OK) goto done;
    wd_store_configure(target);
    ok=wd_store_check(target,version);
done:
    if (source) sqlite3_close(source);
    if (target && sqlite3_close(target)!=SQLITE_OK) ok=false;
    return ok;
}

static int slot(const WCHAR *path,FILETIME *stamp)
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(path,GetFileExInfoStandard,&data))
        return GetLastError()==ERROR_FILE_NOT_FOUND ? 0 : -1;
    if (data.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) return -1;
    *stamp=data.ftLastWriteTime;
    return 1;
}

// Rotate only the two reserved paths inside the application profile. Keep the
// newest verified copy intact until a different copy has been published.
bool wd_store_snapshot(WdStore *writer,int version)
{
    typedef struct { WCHAR dir[WD_PATH],temp[WD_PATH],files[2][WD_PATH]; } Paths;
    Paths *p=calloc(1,sizeof(*p));
    bool ok=false;
    if (!p || !wd_data(p->dir,L"backup") ||
        (!CreateDirectoryW(p->dir,nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)) goto done;
    DWORD attrs=GetFileAttributesW(p->dir);
    if (attrs==INVALID_FILE_ATTRIBUTES || !(attrs&FILE_ATTRIBUTE_DIRECTORY) ||
        (attrs&FILE_ATTRIBUTE_REPARSE_POINT)) goto done;
    if (!wd_join(p->files[0],WD_PATH,p->dir,L"library-1.db") ||
        !wd_join(p->files[1],WD_PATH,p->dir,L"library-2.db")) goto done;
    FILETIME a={},b={};
    int first=slot(p->files[0],&a),second=slot(p->files[1],&b);
    if (first<0 || second<0) goto done;
    int index=first && (!second || CompareFileTime(&a,&b)>0);
    WCHAR leaf[64];
    swprintf(leaf,WD_LEN(leaf),L"pending-%lu-%llu.tmp",GetCurrentProcessId(),GetTickCount64());
    if (!wd_join(p->temp,WD_PATH,p->dir,leaf)) goto done;
    HANDLE h=CreateFileW(p->temp,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                         CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) goto done;
    ok=copy_library(writer,p->temp,version);
    CloseHandle(h);
    if (ok) ok=MoveFileExW(p->temp,p->files[index],MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    if (!ok) DeleteFileW(p->temp);
done:
    free(p);
    return ok;
}
