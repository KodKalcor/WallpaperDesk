#include "store.h"
#include <sqlite3.h>
#include <stdlib.h>
#include <wctype.h>

static sqlite3_stmt *prepare(WdStore *db,const char *sql)
{
    sqlite3_stmt *q=nullptr;
    sqlite3_prepare_v2(db,sql,-1,&q,nullptr);
    return q;
}

static bool execute(WdStore *db,const char *sql)
{
    return sqlite3_exec(db,sql,nullptr,nullptr,nullptr)==SQLITE_OK;
}

static HRESULT finish(WdStore *db,HRESULT hr)
{
    if (SUCCEEDED(hr) && execute(db,"COMMIT")) return hr;
    execute(db,"ROLLBACK");
    return FAILED(hr) ? hr : WD_E_STORE;
}

static bool read_info(sqlite3_stmt *q,WdListInfo *item)
{
    item->id=sqlite3_column_int64(q,0);
    item->revision=sqlite3_column_int64(q,1);
    item->mode=(WdOrder)sqlite3_column_int(q,2);
    item->trigger=(WdTrigger)sqlite3_column_int(q,4);
    if ((unsigned)item->trigger>=WD_TRIGGER_COUNT || (item->trigger && item->mode!=WD_LOOP)) return false;
    const WCHAR *name=sqlite3_column_text16(q,3);
    return name && item->id>0 && item->revision>0 && (unsigned)item->mode<WD_ORDER_COUNT &&
           wd_copy(item->name,WD_SET_NAME,name);
}

void wd_lists_free(WdLists *out)
{
    free(out->items);
    *out=(WdLists){};
}

HRESULT wd_lists(WdStore *db,WdLists *out)
{
    sqlite3_stmt *q=prepare(db,"SELECT id,revision,mode,name,trigger_mode,(SELECT count(*) FROM step WHERE playlist=p.id)"
                              " FROM playlist p ORDER BY id");
    if (!q) return WD_E_STORE;
    WdLists result={};
    unsigned allocated=0;
    int rc;
    while ((rc=sqlite3_step(q))==SQLITE_ROW) {
        if (result.count>=WD_LISTS) break;
        if (result.count==allocated) {
            allocated=allocated ? allocated*2 : 8;
            WdListInfo *p=realloc(result.items,allocated*sizeof(*p));
            if (!p) break;
            result.items=p;
        }
        WdListInfo *item=&result.items[result.count];
        if (!read_info(q,item)) break;
        item->count=(unsigned)sqlite3_column_int(q,5);
        if (item->count>WD_STEPS) break;
        result.count++;
    }
    sqlite3_finalize(q);
    if (rc!=SQLITE_DONE) {
        wd_lists_free(&result);
        return WD_E_STORE;
    }
    *out=result;
    return S_OK;
}

HRESULT wd_list_load(WdStore *db,int64_t id,WdPlaylist *list)
{
    sqlite3_stmt *q=prepare(db,"SELECT p.id,p.revision,p.mode,p.name,p.trigger_mode,s.ordinal,s.asset,"
                              "s.seconds,s.minute,s.fit,c.duration FROM playlist p"
                              " LEFT JOIN step s ON s.playlist=p.id LEFT JOIN catalog c ON c.id=s.asset"
                              " WHERE p.id=? ORDER BY s.ordinal");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,id);
    list->info=(WdListInfo){};
    int rc;
    while ((rc=sqlite3_step(q))==SQLITE_ROW) {
        unsigned n=list->info.count;
        if (!n && !read_info(q,&list->info)) break;
        if (sqlite3_column_type(q,5)==SQLITE_NULL) continue;
        if (n>=WD_STEPS || (unsigned)sqlite3_column_int(q,5)!=n) break;
        list->steps[n]=(WdStep){sqlite3_column_int64(q,6),(unsigned)sqlite3_column_int(q,7),
                             (unsigned)sqlite3_column_int(q,8),(WdFit)sqlite3_column_int(q,9)};
        int64_t ticks=sqlite3_column_int64(q,10);
        list->media_ms[n]=ticks>0 ? ((uint64_t)ticks+WD_MS_100NS/2)/WD_MS_100NS : 0;
        list->info.count++;
    }
    sqlite3_finalize(q);
    if (rc!=SQLITE_DONE) return WD_E_STORE;
    if (!list->info.id) return WD_E_STALE;
    return !list->info.count || wd_steps_valid(list->steps,list->info.count,list->info.mode)
        ? S_OK : WD_E_LIST;
}

static HRESULT write_list(WdStore *db,WdPlaylist *list,int64_t *id)
{
    WdListInfo *v=&list->info;
    sqlite3_stmt *q=prepare(db,v->id ?
        "UPDATE playlist SET name=?,mode=?,trigger_mode=?,revision=revision+1 WHERE id=? AND revision=?" :
        "INSERT INTO playlist(name,mode,trigger_mode,revision) SELECT ?,?,?,1 WHERE (SELECT count(*) FROM playlist)<?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_text16(q,1,v->name,-1,SQLITE_STATIC);
    sqlite3_bind_int(q,2,v->mode);
    sqlite3_bind_int(q,3,v->trigger);
    if (v->id) {
        sqlite3_bind_int64(q,4,v->id);
        sqlite3_bind_int64(q,5,v->revision);
    } else sqlite3_bind_int(q,4,WD_LISTS);
    int rc=sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc==SQLITE_CONSTRAINT) return WD_E_LIST_NAME;
    if (rc!=SQLITE_DONE) return WD_E_STORE;
    if (!sqlite3_changes(db)) return v->id ? WD_E_STALE : WD_E_LIST;
    *id=v->id ? v->id : sqlite3_last_insert_rowid(db);
    if (v->id) {
        if (!v->count) {
            q=prepare(db,"SELECT 1 FROM playing WHERE playlist=? LIMIT 1");
            if (!q) return WD_E_STORE;
            sqlite3_bind_int64(q,1,*id);
            rc=sqlite3_step(q);
            sqlite3_finalize(q);
            if (rc!=SQLITE_DONE) return rc==SQLITE_ROW ? WD_E_ACTIVE : WD_E_STORE;
        }
        q=prepare(db,"DELETE FROM step WHERE playlist=?");
        if (!q) return WD_E_STORE;
        sqlite3_bind_int64(q,1,*id);
        rc=sqlite3_step(q);
        sqlite3_finalize(q);
        if (rc!=SQLITE_DONE) return WD_E_STORE;
    }
    if (!v->count) return S_OK;
    q=prepare(db,"INSERT INTO step(playlist,ordinal,asset,seconds,minute,fit) VALUES(?,?,?,?,?,?)");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,*id);
    for (unsigned i=0;i<v->count;i++) {
        const WdStep *step=&list->steps[i];
        sqlite3_bind_int(q,2,(int)i);
        sqlite3_bind_int64(q,3,step->asset);
        sqlite3_bind_int(q,4,(int)step->seconds);
        sqlite3_bind_int(q,5,(int)step->minute);
        sqlite3_bind_int(q,6,(int)step->fit);
        rc=sqlite3_step(q);
        if (rc!=SQLITE_DONE) break;
        sqlite3_reset(q);
    }
    sqlite3_finalize(q);
    return rc==SQLITE_DONE ? S_OK : rc==SQLITE_CONSTRAINT ? WD_E_LIST : WD_E_STORE;
}

HRESULT wd_list_save(WdStore *db,WdPlaylist *list)
{
    WdListInfo *v=&list->info;
    if (v->id<0 || v->revision<0 || v->revision==INT64_MAX || (unsigned)v->mode>=WD_ORDER_COUNT ||
        (unsigned)v->trigger>=WD_TRIGGER_COUNT || (v->trigger && v->mode!=WD_LOOP) ||
        (v->count && !wd_steps_valid(list->steps,v->count,v->mode))) return WD_E_LIST;
    bool content=false;
    if (!wmemchr(v->name,0,WD_SET_NAME)) return WD_E_LIST_NAME;
    for (const WCHAR *p=v->name;*p;p++) {
        if (*p<32) return WD_E_LIST_NAME;
        if (!iswspace(*p)) content=true;
    }
    if (!content) return WD_E_LIST_NAME;
    bool own=sqlite3_get_autocommit(db)!=0;
    if (own && !execute(db,"BEGIN IMMEDIATE")) return WD_E_STORE;
    int64_t id=0;
    HRESULT hr=write_list(db,list,&id);
    if (own) hr=finish(db,hr);
    if (SUCCEEDED(hr)) {
        v->revision=v->id ? v->revision+1 : 1;
        v->id=id;
    }
    return hr;
}

// The file check can block on storage. Do it on the library worker before
// taking the write lock, then verify both catalog and step inside the write.
static HRESULT restore_step(WdStore *db,const WdPlaylist *list,unsigned index,const WdSource *src)
{
    sqlite3_stmt *q=prepare(db,"UPDATE step SET asset=?1 WHERE playlist=?2 AND ordinal=?3 AND asset=?4"
                              " AND EXISTS(SELECT 1 FROM catalog c JOIN catalog o ON c.original=o.id"
                              " WHERE c.id=?4 AND o.id=?1 AND c.kind=1 AND o.kind=1 AND o.path=?5"
                              " AND o.identity=?6 AND o.size=?7 AND o.modified=?8)");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,src->id);
    sqlite3_bind_int64(q,2,list->info.id);
    sqlite3_bind_int(q,3,(int)index);
    sqlite3_bind_int64(q,4,list->steps[index].asset);
    sqlite3_bind_text16(q,5,src->path,-1,SQLITE_STATIC);
    sqlite3_bind_blob(q,6,&src->stamp,24,SQLITE_STATIC);
    sqlite3_bind_int64(q,7,(int64_t)src->stamp.bytes);
    sqlite3_bind_int64(q,8,(int64_t)src->stamp.modified);
    int rc=sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc!=SQLITE_DONE) return WD_E_STORE;
    if (sqlite3_changes(db)!=1) return WD_E_STALE;
    q=prepare(db,"UPDATE playlist SET revision=revision+1 WHERE id=? AND revision=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,list->info.id);
    sqlite3_bind_int64(q,2,list->info.revision);
    rc=sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc!=SQLITE_DONE) return WD_E_STORE;
    return sqlite3_changes(db)==1 ? S_OK : WD_E_STALE;
}

HRESULT wd_list_restore(WdStore *db,const WdPlaylist *list,unsigned index,int64_t original)
{
    if (original<=0 || !list || list->info.id<=0 || list->info.revision<=0 ||
        list->info.revision==INT64_MAX || index>=list->info.count || index>=WD_STEPS ||
        list->steps[index].asset==original) return E_INVALIDARG;
    WdSource *src=calloc(1,sizeof(*src));
    if (!src) return E_OUTOFMEMORY;
    HRESULT hr=wd_store_get(db,original,src);
    if (SUCCEEDED(hr) && src->kind!=WD_VIDEO) hr=WD_E_STALE;
    if (SUCCEEDED(hr)) {
        bool busy=false;
        HANDLE file=wd_hold_source(src,&busy);
        if (file==INVALID_HANDLE_VALUE) hr=busy ? WD_E_BUSY : WD_E_MOVED;
        else {
            hr=execute(db,"BEGIN IMMEDIATE") ? finish(db,restore_step(db,list,index,src)) : WD_E_STORE;
            CloseHandle(file);
        }
    }
    free(src);
    return hr;
}

HRESULT wd_list_delete(WdStore *db,int64_t id,int64_t revision)
{
    sqlite3_stmt *q=prepare(db,"DELETE FROM playlist WHERE id=? AND revision=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,id);
    sqlite3_bind_int64(q,2,revision);
    int rc=sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc==SQLITE_CONSTRAINT) return WD_E_ACTIVE;
    if (rc!=SQLITE_DONE) return WD_E_STORE;
    return sqlite3_changes(db) ? S_OK : WD_E_STALE;
}

WdPlayback wd_list_playing(WdStore *db,const WCHAR *key)
{
    WdPlayback p={};
    sqlite3_stmt *q=prepare(db,"SELECT playlist,revision,ordinal,seed,marker FROM playing WHERE display=?");
    if (q) {
        sqlite3_bind_text16(q,1,key,-1,SQLITE_STATIC);
        if (sqlite3_step(q)==SQLITE_ROW)
            p=(WdPlayback){sqlite3_column_int64(q,0),sqlite3_column_int64(q,1),
                           sqlite3_column_int(q,2),(uint32_t)sqlite3_column_int64(q,3),sqlite3_column_int64(q,4)};
        sqlite3_finalize(q);
    }
    return p;
}
