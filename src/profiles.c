#include "store.h"
#include <sqlite3.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

// A display key identifies a monitor across topology changes. A group token
// identifies a shared timeline even when the first monitor is unplugged.
int64_t wd_group_id(void)
{
    uint64_t value=0;
    do sqlite3_randomness(sizeof(value),&value); while (!(value&INT64_MAX));
    return (int64_t)(value&INT64_MAX);
}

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

static bool valid(WdBinding b)
{
    if (!b.asset.id) return !b.playing.id && !b.group && b.mode==WD_SINGLE;
    return b.asset.id>0 && (unsigned)b.asset.fit<WD_FIT_COUNT && b.asset.matte<=0xffffff &&
           (unsigned)b.mode<=WD_SPAN && b.group>=0 && ((b.group==0)==(b.mode==WD_SINGLE)) &&
           (!b.playing.id || (b.playing.id>0 && b.playing.revision>0 &&
                              (unsigned)b.playing.position<WD_STEPS));
}

static bool same(const WCHAR *a,const WCHAR *b)
{
    return CompareStringOrdinal(a,-1,b,-1,TRUE)==CSTR_EQUAL;
}

static bool unique(const WdOutput *outputs,int i,unsigned mask)
{
    if (!outputs[i].key[0]) return false;
    for (int j=0;j<i;j++) if ((mask&(1u<<j)) && same(outputs[j].key,outputs[i].key)) return false;
    return true;
}

HRESULT wd_layout_read(WdStore *db,const WdOutput *outputs,int count,int64_t profile,
                       WdBinding *rows,unsigned *mask)
{
    if (!db || !outputs || !rows || !mask || profile<0 || count<1 || count>WD_MAX_OUTPUTS)
        return E_INVALIDARG;
    *mask=0;
    memset(rows,0,(size_t)count*sizeof(*rows));
    if (!execute(db,"BEGIN")) return WD_E_STORE;
    sqlite3_stmt *q=prepare(db,profile ?
        "SELECT asset,fit,matte,playlist,revision,ordinal,seed,layout,cluster,marker "
        "FROM profile_display WHERE display=? AND profile=?" :
        "SELECT a.asset,a.fit,a.matte,p.playlist,p.revision,p.ordinal,p.seed,g.layout,g.cluster,p.marker "
        "FROM assignment a LEFT JOIN playing p USING(display) LEFT JOIN grouping g USING(display) "
        "WHERE a.display=?");
    if (!q) return finish(db,WD_E_STORE);
    HRESULT hr=S_OK;
    unsigned found=0;
    for (int i=0;i<count;i++) {
        if (!unique(outputs,i,found)) continue;
        sqlite3_reset(q);
        sqlite3_bind_text16(q,1,outputs[i].key,-1,SQLITE_STATIC);
        if (profile) sqlite3_bind_int64(q,2,profile);
        int rc=sqlite3_step(q);
        if (rc==SQLITE_DONE) continue;
        if (rc!=SQLITE_ROW) { hr=WD_E_STORE; break; }
        rows[i]=(WdBinding){
            .asset={sqlite3_column_int64(q,0),(WdFit)sqlite3_column_int(q,1),
                    (COLORREF)sqlite3_column_int64(q,2)},
            .playing={sqlite3_column_int64(q,3),sqlite3_column_int64(q,4),sqlite3_column_int(q,5),
                      (uint32_t)sqlite3_column_int64(q,6),sqlite3_column_int64(q,9)},
            .mode=(WdLayout)sqlite3_column_int(q,7),.group=sqlite3_column_int64(q,8)
        };
        if (!valid(rows[i])) { hr=WD_E_STORE; break; }
        found|=1u<<i;
    }
    sqlite3_finalize(q);
    hr=finish(db,hr);
    if (SUCCEEDED(hr)) *mask=found;
    return SUCCEEDED(hr) && profile && !found ? WD_E_DISPLAY : hr;
}

HRESULT wd_layout_write(WdStore *db,const WdOutput *outputs,int count,
                        const WdBinding *rows,unsigned mask)
{
    if (!db || !outputs || !rows || count<1 || count>WD_MAX_OUTPUTS || !mask || mask>=(1u<<count))
        return E_INVALIDARG;
    if (!execute(db,"BEGIN IMMEDIATE")) return WD_E_STORE;
    sqlite3_stmt *q=nullptr;
    HRESULT hr=S_OK;
    for (int i=0;i<count;i++) {
        if (!(mask&(1u<<i))) continue;
        WdBinding b=rows[i];
        if (!valid(b) || !unique(outputs,i,mask)) { hr=E_INVALIDARG; break; }
        const WCHAR *key=outputs[i].key;
        // Replacing an assignment cascades to the old playlist and group.
        hr=b.playing.id ? wd_list_play(db,key,b.asset,b.playing) : wd_store_assign(db,key,b.asset);
        if (FAILED(hr)) break;
        if (!b.group) continue;
        if (!q) q=prepare(db,"INSERT INTO grouping(display,cluster,layout) VALUES(?,?,?)");
        if (!q) { hr=WD_E_STORE; break; }
        sqlite3_reset(q);
        sqlite3_bind_text16(q,1,key,-1,SQLITE_STATIC);
        sqlite3_bind_int64(q,2,b.group);
        sqlite3_bind_int(q,3,b.mode);
        if (sqlite3_step(q)!=SQLITE_DONE) { hr=WD_E_STORE; break; }
    }
    sqlite3_finalize(q);
    return finish(db,hr);
}

void wd_profiles_free(WdProfiles *out)
{
    free(out->items);
    *out=(WdProfiles){};
}

HRESULT wd_profiles(WdStore *db,WdProfiles *out)
{
    if (!db || !out) return E_INVALIDARG;
    *out=(WdProfiles){};
    sqlite3_stmt *q=prepare(db,"SELECT p.id,p.name,count(*) FROM profile p "
        "JOIN profile_display d ON p.id=d.profile GROUP BY p.id ORDER BY p.name COLLATE NOCASE,p.id");
    if (!q) return WD_E_STORE;
    HRESULT hr=S_OK;
    int rc;
    while ((rc=sqlite3_step(q))==SQLITE_ROW) {
        if (out->count>=WD_LISTS) { hr=WD_E_STORE; break; }
        if (!(out->count%16)) {
            WdProfile *v=realloc(out->items,(out->count+16)*sizeof(*v));
            if (!v) { hr=E_OUTOFMEMORY; break; }
            out->items=v;
        }
        WdProfile *p=&out->items[out->count++];
        p->id=sqlite3_column_int64(q,0);
        p->screens=(unsigned)sqlite3_column_int(q,2);
        const WCHAR *name=sqlite3_column_text16(q,1);
        if (!name || !wd_copy(p->name,WD_LEN(p->name),name)) { hr=WD_E_STORE; break; }
    }
    sqlite3_finalize(q);
    if (SUCCEEDED(hr) && rc!=SQLITE_DONE) hr=WD_E_STORE;
    if (FAILED(hr)) wd_profiles_free(out);
    return hr;
}

HRESULT wd_profile_save(WdStore *db,const WCHAR *name,const WdOutput *outputs,int count,int64_t *id)
{
    if (!db || !id || !outputs || count<1 || count>WD_MAX_OUTPUTS || !name || !*name ||
        wcslen(name)>=WD_SET_NAME || iswspace(name[0]) || iswspace(name[wcslen(name)-1])) return E_INVALIDARG;
    for (const WCHAR *p=name;*p;p++) if (iswcntrl(*p)) return E_INVALIDARG;
    if (!execute(db,"BEGIN IMMEDIATE")) return WD_E_STORE;
    WdProfiles known={};
    HRESULT hr=wd_profiles(db,&known);
    if (SUCCEEDED(hr) && known.count>=WD_LISTS) hr=WD_E_TOO_BIG;
    for (unsigned i=0;i<known.count;i++) if (same(known.items[i].name,name)) hr=WD_E_DUPLICATE;
    wd_profiles_free(&known);
    if (FAILED(hr)) return finish(db,hr);
    sqlite3_stmt *q=prepare(db,"INSERT INTO profile(name) VALUES(?)");
    if (!q) return finish(db,WD_E_STORE);
    sqlite3_bind_text16(q,1,name,-1,SQLITE_STATIC);
    int rc=sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc!=SQLITE_DONE) return finish(db,WD_E_STORE);
    int64_t key=sqlite3_last_insert_rowid(db);
    // Include empty displays so applying a profile also restores a cleared screen.
    q=prepare(db,"INSERT INTO profile_display(profile,display,asset,fit,matte,playlist,revision,ordinal,seed,cluster,layout,marker) "
        "SELECT ?1,?2,a.asset,a.fit,a.matte,p.playlist,p.revision,p.ordinal,p.seed,g.cluster,g.layout,p.marker "
        "FROM (SELECT 1) LEFT JOIN assignment a ON a.display=?2 "
        "LEFT JOIN playing p ON p.display=a.display LEFT JOIN grouping g ON g.display=a.display");
    if (!q) return finish(db,WD_E_STORE);
    unsigned mask=0;
    for (int i=0;i<count;i++) {
        if (!outputs[i].key[0]) continue;
        if (!unique(outputs,i,mask)) { hr=WD_E_DISPLAY; break; }
        sqlite3_reset(q);
        sqlite3_bind_int64(q,1,key);
        sqlite3_bind_text16(q,2,outputs[i].key,-1,SQLITE_STATIC);
        if (sqlite3_step(q)!=SQLITE_DONE) { hr=WD_E_STORE; break; }
        mask|=1u<<i;
    }
    sqlite3_finalize(q);
    if (SUCCEEDED(hr) && !mask) hr=WD_E_DISPLAY;
    hr=finish(db,hr);
    if (SUCCEEDED(hr)) *id=key;
    return hr;
}

HRESULT wd_profile_delete(WdStore *db,int64_t id)
{
    if (!db || id<=0) return E_INVALIDARG;
    sqlite3_stmt *q=prepare(db,"DELETE FROM profile WHERE id=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,id);
    int rc=sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc==SQLITE_CONSTRAINT) return WD_E_ACTIVE;
    if (rc!=SQLITE_DONE) return WD_E_STORE;
    return sqlite3_changes(db) ? S_OK : WD_E_STALE;
}
