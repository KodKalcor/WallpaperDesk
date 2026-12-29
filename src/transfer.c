#include "transfer.h"
#include "child.h"
#include "plan.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    WdPlan plan;
    WdSource source;
    WdPoster poster;
    WdStamp identity[WD_STEPS];
    WCHAR base[WD_PATH],temp[WD_PATH],path[WD_PATH];
} Transfer;

static bool location(Transfer *t,const WCHAR *file)
{
    WCHAR *leaf=nullptr;
    DWORD size=GetFullPathNameW(file,WD_PATH,t->path,&leaf);
    if (!size || size>=WD_PATH || !leaf || !*leaf || t->path[1]!=L':' ||
        t->path[2]!=L'\\' || wcspbrk(t->path+3,L":*?\"<>|/")) return false;
    size_t dir=(size_t)(leaf-t->path);
    memcpy(t->base,t->path,dir*sizeof(WCHAR));
    t->base[dir]=0;
    WCHAR drive[]={t->path[0],L':',L'\\',0};
    return GetDriveTypeW(drive)==DRIVE_FIXED;
}

static HRESULT read_plan(Transfer *t)
{
    WdStamp stamp;
    HANDLE h=wd_open_source(t->path,&stamp,nullptr);
    if (h==INVALID_HANDLE_VALUE) return WD_E_MOVED;
    HRESULT hr=WD_E_LIST;
    if (stamp.bytes && stamp.bytes<=WD_PLAN_LIMIT) {
        char *data=malloc((size_t)stamp.bytes+1);
        DWORD n=0;
        if (!data) hr=E_OUTOFMEMORY;
        else if (ReadFile(h,data,(DWORD)stamp.bytes,&n,nullptr) && n==stamp.bytes &&
                 !memchr(data,0,n)) {
            data[n]=0;
            if (wd_plan_parse(&t->plan,data)) hr=S_OK;
        }
        free(data);
    }
    CloseHandle(h);
    return hr;
}

static bool source_path(Transfer *t,const char *name)
{
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,t->temp,WD_PATH)) return false;
    for (WCHAR *p=t->temp;*p;p++) if (*p==L'/') *p=L'\\';
    if (t->temp[0]==L'\\') return false;
    if (t->temp[1]==L':') {
        if (t->temp[2]!=L'\\' || !wd_copy(t->path,WD_PATH,t->temp)) return false;
    } else if (wcschr(t->temp,L':') || !wd_join(t->path,WD_PATH,t->base,t->temp)) return false;
    DWORD n=GetFullPathNameW(t->path,WD_PATH,t->source.path,nullptr);
    return n && n<WD_PATH && wd_file_kind(t->source.path,&t->source.kind);
}

static bool execute(sqlite3 *db,const char *sql)
{
    return sqlite3_exec(db,sql,nullptr,nullptr,nullptr)==SQLITE_OK;
}

static bool cancelled(HANDLE cancel)
{
    return cancel && WaitForSingleObject(cancel,0)==WAIT_OBJECT_0;
}

// Decode outside the write transaction. SQLite can spill the staged thumbnails
// to a private temporary file, so a 512-step import needs one poster buffer.
static HRESULT stage(Transfer *t,WdStore *db,HANDLE job,HANDLE cancel)
{
    sqlite3_stmt *insert=nullptr;
    if (!execute(db,"CREATE TEMP TABLE wd_pending(idx INTEGER PRIMARY KEY,src BLOB,poster BLOB)") ||
        sqlite3_prepare_v2(db,"INSERT INTO temp.wd_pending VALUES(?,?,?)",-1,&insert,nullptr)!=SQLITE_OK)
        return WD_E_STORE;
    HRESULT hr=S_OK;
    for (unsigned i=0;i<t->plan.deck.count;i++) {
        if (cancelled(cancel)) { hr=E_ABORT; break; }
        WdSource *s=&t->source;
        *s=(WdSource){};
        if (!source_path(t,t->plan.paths[i])) { hr=WD_E_FORMAT; break; }
        HANDLE h=wd_open_source(s->path,&t->identity[i],nullptr);
        if (h==INVALID_HANDLE_VALUE) { hr=WD_E_MOVED; break; }
        CloseHandle(h);
        bool repeated=false;
        for (unsigned j=0;j<i;j++)
            if (!memcmp(&t->identity[j],&t->identity[i],sizeof(WdStamp))) { repeated=true; break; }
        if (repeated) continue;
        int64_t id;
        hr=wd_store_lookup(db,&t->identity[i],&id);
        if (FAILED(hr)) break;
        if (hr==S_OK) continue;
        hr=wd_probe_source(job,s,&t->poster,cancel);
        if (FAILED(hr)) break;
        if (memcmp(&s->stamp,&t->identity[i],sizeof(WdStamp))) { hr=WD_E_MOVED; break; }
        sqlite3_bind_int(insert,1,(int)i);
        sqlite3_bind_blob(insert,2,s,sizeof(*s),SQLITE_STATIC);
        sqlite3_bind_blob(insert,3,t->poster.bytes,(int)t->poster.size,SQLITE_STATIC);
        if (sqlite3_step(insert)!=SQLITE_DONE) { hr=WD_E_STORE; break; }
        sqlite3_reset(insert);
        sqlite3_clear_bindings(insert);
    }
    sqlite3_finalize(insert);
    return hr;
}

static HRESULT commit_plan(Transfer *t,WdStore *db,WdPlaylist *list,HANDLE cancel)
{
    if (!execute(db,"BEGIN IMMEDIATE")) return WD_E_STORE;
    sqlite3_stmt *read=nullptr;
    HRESULT hr=WD_E_STORE;
    if (sqlite3_prepare_v2(db,"SELECT src,poster FROM temp.wd_pending ORDER BY idx",
                          -1,&read,nullptr)==SQLITE_OK) {
        int rc;
        while ((rc=sqlite3_step(read))==SQLITE_ROW) {
            if (cancelled(cancel)) { hr=E_ABORT; break; }
            int size=sqlite3_column_bytes(read,1);
            const void *source=sqlite3_column_blob(read,0),*poster=sqlite3_column_blob(read,1);
            if (!source || !poster || sqlite3_column_bytes(read,0)!=(int)sizeof(WdSource) ||
                size<=0 || size>WD_POSTER_BYTES) { hr=WD_E_STORE; break; }
            memcpy(&t->source,source,sizeof(t->source));
            t->poster.size=(unsigned)size;
            memcpy(t->poster.bytes,poster,(size_t)size);
            hr=wd_store_add(db,&t->source,&t->poster,0);
            if (hr==WD_E_DUPLICATE) hr=S_OK;
            if (FAILED(hr)) break;
        }
        if (rc==SQLITE_DONE) hr=S_OK;
        else if (SUCCEEDED(hr)) hr=WD_E_STORE;
    }
    sqlite3_finalize(read);
    list->info.mode=t->plan.mode;
    list->info.trigger=t->plan.trigger;
    list->info.count=t->plan.deck.count;
    for (unsigned i=0;SUCCEEDED(hr) && i<list->info.count;i++) {
        list->steps[i]=t->plan.deck.steps[i];
        if (wd_store_lookup(db,&t->identity[i],&list->steps[i].asset)!=S_OK) hr=WD_E_MOVED;
    }
    if (cancelled(cancel)) hr=E_ABORT;
    if (SUCCEEDED(hr)) hr=wd_list_save(db,list);
    if (SUCCEEDED(hr) && execute(db,"COMMIT")) return S_OK;
    execute(db,"ROLLBACK");
    return FAILED(hr) ? hr : WD_E_STORE;
}

HRESULT wd_list_import(WdStore *db,const WCHAR *file,const WCHAR *name,WdPlaylist *list,HANDLE cancel)
{
    *list=(WdPlaylist){};
    if (!wd_copy(list->info.name,WD_SET_NAME,name)) return WD_E_LIST_NAME;
    Transfer *t=calloc(1,sizeof(*t));
    if (!t) return E_OUTOFMEMORY;
    HRESULT hr=location(t,file) ? read_plan(t) : WD_E_MOVED;
    if (SUCCEEDED(hr)) {
        HANDLE job=wd_job();
        if (job) {
            hr=stage(t,db,job,cancel);
            CloseHandle(job);
            if (SUCCEEDED(hr)) hr=commit_plan(t,db,list,cancel);
            execute(db,"DROP TABLE IF EXISTS temp.wd_pending");
        } else hr=E_FAIL;
    }
    wd_plan_release(&t->plan);
    free(t);
    if (FAILED(hr)) *list=(WdPlaylist){};
    return hr;
}

static bool line(HANDLE file,const char *data,DWORD *total)
{
    size_t n=strlen(data);
    if (n>WD_PLAN_LIMIT-*total) return false;
    DWORD done=0;
    *total+=(DWORD)n;
    return WriteFile(file,data,(DWORD)n,&done,nullptr) && done==n;
}

static HRESULT write_plan(WdStore *db,const WdPlaylist *list,Transfer *t,HANDLE h)
{
    char *text=malloc(WD_PATH*4);
    if (!text) return E_OUTOFMEMORY;
    DWORD total=0;
    size_t base=wcslen(t->base);
    snprintf(text,64,"WallpaperDesk/1\t%s\n",wd_order_text(list->info.mode));
    HRESULT hr=line(h,text,&total) ? S_OK : E_FAIL;
    if (SUCCEEDED(hr) && list->info.trigger!=WD_TIMED) {
        const char *event=list->info.trigger==WD_ON_SIGNIN ? "# WallpaperDesk:signin\n" : "# WallpaperDesk:theme\n";
        if (!line(h,event,&total)) hr=E_FAIL;
    }
    for (unsigned i=0;SUCCEEDED(hr) && i<list->info.count;i++) {
        const WdStep *step=&list->steps[i];
        hr=wd_store_get(db,step->asset,&t->source);
        if (FAILED(hr)) break;
        WCHAR *path=t->source.path;
        if (!wcsncmp(path,t->base,base)) path+=base;
        for (WCHAR *p=path;*p;++p) if (*p==L'\\') *p=L'/';
        int n=snprintf(text,64,"%u\t%02u:%02u\t%s\t",step->seconds,step->minute/60,
                       step->minute%60,wd_fit_text(step->fit));
        if (n<0 || n>=64 || wcspbrk(path,L"\r\n\t") ||
            !WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path,-1,
                                 text+n,WD_PATH*4-n,nullptr,nullptr)) hr=WD_E_FORMAT;
        else if (!line(h,text,&total) || !line(h,"\n",&total)) hr=E_FAIL;
    }
    free(text);
    return hr;
}

HRESULT wd_list_export(WdStore *db,const WCHAR *file,const WdPlaylist *list)
{
    if (!wd_steps_valid(list->steps,list->info.count,list->info.mode)) return WD_E_LIST;
    Transfer *t=calloc(1,sizeof(*t));
    if (!t) return E_OUTOFMEMORY;
    HRESULT hr=WD_E_MOVED;
    if (location(t,file)) {
        HANDLE h=CreateFileW(t->path,GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL,nullptr);
        if (h==INVALID_HANDLE_VALUE) hr=HRESULT_FROM_WIN32(GetLastError());
        else {
            hr=write_plan(db,list,t,h);
            if (SUCCEEDED(hr) && !FlushFileBuffers(h)) hr=HRESULT_FROM_WIN32(GetLastError());
            if (FAILED(hr)) {
                FILE_DISPOSITION_INFO remove_file={TRUE};
                SetFileInformationByHandle(h,FileDispositionInfo,&remove_file,sizeof(remove_file));
            }
            CloseHandle(h);
        }
    }
    free(t);
    return hr;
}
