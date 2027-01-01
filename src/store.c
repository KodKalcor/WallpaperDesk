#include "store_internal.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static_assert(sizeof(WdStamp)==40);
static_assert(sizeof(WCHAR)==2);

static const char schema[]=
    "CREATE TABLE IF NOT EXISTS catalog("
    "id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "path TEXT NOT NULL UNIQUE CHECK(length(path) BETWEEN 1 AND 32767),"
    "identity BLOB NOT NULL UNIQUE CHECK(length(identity)=24),"
    "size INTEGER NOT NULL CHECK(size>0), modified INTEGER NOT NULL,"
    "kind INTEGER NOT NULL CHECK(kind IN(0,1)),"
    "width INTEGER NOT NULL CHECK(width BETWEEN 1 AND 8192),"
    "height INTEGER NOT NULL CHECK(height BETWEEN 1 AND 8192),"
    "duration INTEGER NOT NULL CHECK(duration>=0),fps INTEGER NOT NULL,"
    "favorite INTEGER NOT NULL DEFAULT 0 CHECK(favorite IN(0,1))) STRICT;"
    "CREATE TABLE IF NOT EXISTS poster("
    "id INTEGER PRIMARY KEY REFERENCES catalog(id) ON DELETE CASCADE,"
    "data BLOB NOT NULL CHECK(length(data) BETWEEN 1 AND 655360)) STRICT;"
    "CREATE TABLE IF NOT EXISTS assignment("
    "display TEXT PRIMARY KEY NOT NULL COLLATE NOCASE,"
    "asset INTEGER NOT NULL REFERENCES catalog(id) ON DELETE RESTRICT,"
    "fit INTEGER NOT NULL CHECK(fit BETWEEN 0 AND 3),"
    "matte INTEGER NOT NULL CHECK(matte BETWEEN 0 AND 16777215)) STRICT;"
    "CREATE INDEX IF NOT EXISTS assignment_asset ON assignment(asset);"
    "CREATE TABLE IF NOT EXISTS settings("
    "id INTEGER PRIMARY KEY CHECK(id=1), preset INTEGER NOT NULL CHECK(preset BETWEEN 0 AND 3),"
    "fps INTEGER NOT NULL CHECK(fps IN(15,24,30,60)),"
    "covered INTEGER NOT NULL CHECK(covered IN(0,1)),"
    "battery INTEGER NOT NULL CHECK(battery IN(0,1))) STRICT;"
    "INSERT OR IGNORE INTO settings VALUES(1,0,30,1,1);"
    "PRAGMA user_version=1;";

static const char playback[]=
    "ALTER TABLE settings ADD COLUMN gpu INTEGER NOT NULL DEFAULT 0 CHECK(gpu BETWEEN 0 AND 2);"
    "ALTER TABLE settings ADD COLUMN sound INTEGER NOT NULL DEFAULT 0 CHECK(sound IN(0,1));"
    "ALTER TABLE settings ADD COLUMN volume INTEGER NOT NULL DEFAULT 25 CHECK(volume BETWEEN 0 AND 100);"
    "ALTER TABLE settings ADD COLUMN speaker INTEGER NOT NULL DEFAULT 0 CHECK(speaker BETWEEN 0 AND 7);"
    "PRAGMA user_version=2;";

static const char playlists[]=
    "CREATE TABLE playlist("
    "id INTEGER PRIMARY KEY AUTOINCREMENT, revision INTEGER NOT NULL CHECK(revision>0),"
    "name TEXT NOT NULL UNIQUE COLLATE NOCASE CHECK(length(name) BETWEEN 1 AND 96),"
    "mode INTEGER NOT NULL CHECK(mode BETWEEN 0 AND 3)) STRICT;"
    "CREATE TABLE step("
    "playlist INTEGER NOT NULL REFERENCES playlist(id) ON DELETE CASCADE,"
    "ordinal INTEGER NOT NULL CHECK(ordinal BETWEEN 0 AND 511),"
    "asset INTEGER NOT NULL REFERENCES catalog(id) ON DELETE RESTRICT,"
    "seconds INTEGER NOT NULL CHECK(seconds BETWEEN 0 AND 86400),"
    "minute INTEGER NOT NULL CHECK(minute BETWEEN 0 AND 1439),"
    "fit INTEGER NOT NULL CHECK(fit BETWEEN 0 AND 3),PRIMARY KEY(playlist,ordinal)) STRICT;"
    "CREATE INDEX step_asset ON step(asset);"
    "CREATE TABLE playing("
    "display TEXT PRIMARY KEY NOT NULL COLLATE NOCASE REFERENCES assignment(display) ON DELETE CASCADE,"
    "playlist INTEGER NOT NULL REFERENCES playlist(id) ON DELETE RESTRICT,"
    "revision INTEGER NOT NULL CHECK(revision>0),"
    "ordinal INTEGER NOT NULL CHECK(ordinal BETWEEN 0 AND 511),"
    "seed INTEGER NOT NULL CHECK(seed BETWEEN 0 AND 4294967295)) STRICT;"
    "PRAGMA user_version=3;";

static const char layouts[]=
    "CREATE TABLE grouping("
    "display TEXT PRIMARY KEY NOT NULL COLLATE NOCASE REFERENCES assignment(display) ON DELETE CASCADE,"
    "cluster INTEGER NOT NULL CHECK(cluster>0),layout INTEGER NOT NULL CHECK(layout IN(1,2))) STRICT;"
    "CREATE TABLE profile("
    "id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "name TEXT NOT NULL UNIQUE COLLATE NOCASE CHECK(length(name) BETWEEN 1 AND 96)) STRICT;"
    "CREATE TABLE profile_display("
    "profile INTEGER NOT NULL REFERENCES profile(id) ON DELETE CASCADE,"
    "display TEXT NOT NULL COLLATE NOCASE, asset INTEGER REFERENCES catalog(id) ON DELETE RESTRICT,"
    "fit INTEGER,matte INTEGER,playlist INTEGER REFERENCES playlist(id) ON DELETE RESTRICT,"
    "revision INTEGER,ordinal INTEGER,seed INTEGER,cluster INTEGER,layout INTEGER,"
    "PRIMARY KEY(profile,display)) STRICT;"
    "CREATE INDEX profile_asset ON profile_display(asset);"
    "CREATE INDEX profile_playlist ON profile_display(playlist);"
    "PRAGMA user_version=4;";

static const char controls[]=
    "CREATE TABLE app_rule("
    "id INTEGER PRIMARY KEY AUTOINCREMENT,rank INTEGER NOT NULL,"
    "target TEXT NOT NULL CHECK(length(target) BETWEEN 1 AND 32767),"
    "reaction INTEGER NOT NULL CHECK(reaction BETWEEN 0 AND 4),"
    "profile INTEGER REFERENCES profile(id) ON DELETE RESTRICT,"
    "enabled INTEGER NOT NULL CHECK(enabled IN(0,1))) STRICT;"
    "CREATE INDEX rule_profile ON app_rule(profile);"
    "CREATE TABLE shortcut("
    "id INTEGER PRIMARY KEY AUTOINCREMENT,mods INTEGER NOT NULL CHECK(mods BETWEEN 1 AND 7),"
    "keycode INTEGER NOT NULL CHECK(keycode BETWEEN 1 AND 255),"
    "command INTEGER NOT NULL CHECK(command BETWEEN 0 AND 11),"
    "screen INTEGER NOT NULL CHECK(screen BETWEEN 0 AND 7),"
    "profile INTEGER REFERENCES profile(id) ON DELETE RESTRICT,"
    "UNIQUE(mods,keycode)) STRICT;"
    "CREATE INDEX shortcut_profile ON shortcut(profile);"
    "PRAGMA user_version=5;";

static const char events[]=
    "ALTER TABLE playlist ADD COLUMN trigger_mode INTEGER NOT NULL DEFAULT 0 "
    "CHECK(trigger_mode BETWEEN 0 AND 2 AND (trigger_mode=0 OR mode=0));"
    "ALTER TABLE playing ADD COLUMN marker INTEGER NOT NULL DEFAULT 0 CHECK(marker>=0);"
    "ALTER TABLE profile_display ADD COLUMN marker INTEGER;"
    "PRAGMA user_version=6;";

static const char release_delay[]=
    "ALTER TABLE settings ADD COLUMN unload_seconds INTEGER NOT NULL DEFAULT 30 "
    "CHECK(unload_seconds BETWEEN 0 AND 3600);"
    "PRAGMA user_version=7;";

static const char transitions[]=
    "ALTER TABLE settings ADD COLUMN fade_ms INTEGER NOT NULL DEFAULT 5000 "
    "CHECK(fade_ms BETWEEN 0 AND 10000);"
    "ALTER TABLE settings ADD COLUMN update_mode INTEGER NOT NULL DEFAULT 0 "
    "CHECK(update_mode BETWEEN 0 AND 2);"
    "PRAGMA user_version=8;";

static const char sync_hidden[]=
    "ALTER TABLE settings ADD COLUMN sync_hidden INTEGER NOT NULL DEFAULT 1 "
    "CHECK(sync_hidden IN (0,1));"
    "PRAGMA user_version=9;";

// A render always refers to an earlier library entry. Clearing its parent
// must never delete the rendered video or change a playlist assignment.
static const char renders[]=
    "ALTER TABLE catalog ADD COLUMN original INTEGER REFERENCES catalog(id) ON DELETE SET NULL "
    "CHECK(original>0 AND original<id);"
    "CREATE INDEX catalog_original ON catalog(original) WHERE original IS NOT NULL;"
    "CREATE TRIGGER forget_render AFTER UPDATE OF identity,size,modified,kind ON catalog "
    "WHEN OLD.identity<>NEW.identity OR OLD.size<>NEW.size OR OLD.modified<>NEW.modified OR OLD.kind<>NEW.kind "
    "BEGIN "
    "UPDATE catalog SET original=NULL WHERE id=NEW.id AND original IS NOT NULL;"
    "UPDATE catalog SET original=NULL WHERE original=NEW.id;"
    "END;"
    "PRAGMA user_version=10;";

static bool exec(WdStore *db,const char *sql)
{
    return sqlite3_exec(db,sql,nullptr,nullptr,nullptr)==SQLITE_OK;
}

static bool enable_wal(WdStore *db)
{
    // Two clients opening a new or restored file may both try to promote a
    // read lock to change journal mode. SQLite can return BUSY immediately
    // instead of calling the busy handler to avoid a deadlock. Retry only
    // after sqlite3_exec has finalized the statement and released its lock.
    uint64_t until=GetTickCount64()+850;
    for (DWORD wait=1;;) {
        int rc=sqlite3_exec(db,"PRAGMA journal_mode=WAL",nullptr,nullptr,nullptr);
        if (rc!=SQLITE_BUSY || GetTickCount64()>=until) return rc==SQLITE_OK;
        Sleep(wait);
        if (wait<32) wait*=2;
    }
}
static sqlite3_stmt *prepare(WdStore *db,const char *sql)
{
    sqlite3_stmt *q=nullptr;
    sqlite3_prepare_v2(db,sql,-1,&q,nullptr);
    return q;
}
static int step(sqlite3_stmt *q)
{
    return q ? sqlite3_step(q) : SQLITE_ERROR;
}

static int schema_version(WdStore *db)
{
    sqlite3_stmt *q=prepare(db,"PRAGMA user_version");
    int version=step(q)==SQLITE_ROW ? sqlite3_column_int(q,0) : -1;
    sqlite3_finalize(q);
    return version;
}

enum { LATEST_SCHEMA=10 };

static bool migrate(WdStore *db,int version,HRESULT *result)
{
    if (version==LATEST_SCHEMA) return true;
    *result=WD_E_MIGRATION;
    if (!exec(db,"BEGIN IMMEDIATE")) return false;
    // Another process may have upgraded the database before we got the write lock.
    version=schema_version(db);
    if (version>0 && version<LATEST_SCHEMA && !wd_store_snapshot(db,version)) {
        *result=WD_E_BACKUP;
        exec(db,"ROLLBACK");
        return false;
    }
    if (!version) {
        // A new SQLite file has no tables. Never initialize over an
        // unversioned schema from a different application.
        sqlite3_stmt *q=prepare(db,"SELECT 1 FROM sqlite_schema LIMIT 1");
        if (step(q)!=SQLITE_DONE) version=-1;
        sqlite3_finalize(q);
    }
    bool ok=version>=0 && version<=LATEST_SCHEMA &&
        (version>=1 || exec(db,schema)) && (version>=2 || exec(db,playback)) &&
        (version>=3 || exec(db,playlists)) && (version>=4 || exec(db,layouts)) &&
        (version>=5 || exec(db,controls)) && (version>=6 || exec(db,events)) &&
        (version>=7 || exec(db,release_delay)) && (version>=8 || exec(db,transitions)) &&
        (version>=9 || exec(db,sync_hidden)) && (version>=10 || exec(db,renders)) &&
        (version==LATEST_SCHEMA || wd_store_check(db,LATEST_SCHEMA)) && exec(db,"COMMIT");
    if (!ok) exec(db,"ROLLBACK");
    return ok;
}

void wd_store_configure(WdStore *db)
{
    sqlite3_busy_timeout(db,850);
    sqlite3_limit(db,SQLITE_LIMIT_LENGTH,2*1024*1024);
    sqlite3_db_config(db,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);
    sqlite3_db_config(db,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr);
    sqlite3_db_config(db,SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION,0,nullptr);
}

WdStore *wd_store_open(void)
{
    HRESULT result;
    return wd_store_open_result(&result);
}

WdStore *wd_store_open_result(HRESULT *result)
{
    *result=WD_E_STORE;
    WCHAR *path=malloc(WD_PATH*sizeof(WCHAR));
    WdStore *db=nullptr;
    if (!path || !wd_data(path,L"library.db") || sqlite3_open16(path,&db)!=SQLITE_OK) goto error;
    wd_store_configure(db);
    int version=schema_version(db);
    if (version<0) goto error;
    if (version>LATEST_SCHEMA) { *result=WD_E_NEWER_DB; goto error; }
    if (!enable_wal(db) || !exec(db,"PRAGMA foreign_keys=ON;"
                "PRAGMA synchronous=FULL; PRAGMA cache_size=-768; PRAGMA wal_autocheckpoint=256;")) goto error;
    if (!migrate(db,version,result)) goto error;
    *result=S_OK;
    free(path);
    return db;
error:
    free(path);
    if (db) sqlite3_close(db);
    return nullptr;
}

void wd_store_close(WdStore *db)
{
    if (db) sqlite3_close(db);
}

HRESULT wd_store_lookup(WdStore *db,const WdStamp *stamp,int64_t *id)
{
    sqlite3_stmt *q=prepare(db,"SELECT id,size,modified FROM catalog WHERE identity=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_blob(q,1,stamp,24,SQLITE_STATIC);
    int rc=step(q);
    HRESULT hr=rc==SQLITE_DONE ? S_FALSE : WD_E_STORE;
    if (rc==SQLITE_ROW) {
        *id=sqlite3_column_int64(q,0);
        bool match=(uint64_t)sqlite3_column_int64(q,1)==stamp->bytes &&
                   (uint64_t)sqlite3_column_int64(q,2)==stamp->modified;
        hr=match ? S_OK : WD_E_MOVED;
    }
    sqlite3_finalize(q);
    return hr;
}

static HRESULT add(WdStore *db,WdSource *s,const WdPoster *p,int64_t replace,
                   int64_t original,const WdStamp *stamp)
{
    if (!p || !p->size || p->size>WD_POSTER_BYTES || !s->path[0] || !s->stamp.bytes ||
        !wd_valid_bitmap((unsigned)s->width,(unsigned)s->height)) return E_INVALIDARG;
    // A playlist import owns the outer transaction for all assets and steps.
    bool own=sqlite3_get_autocommit(db)!=0;
    if (own && !exec(db,"BEGIN IMMEDIATE")) return WD_E_STORE;
    HRESULT hr=WD_E_STORE;
    sqlite3_stmt *q=prepare(db,replace ?
        "UPDATE catalog SET path=?,identity=?,size=?,modified=?,kind=?,width=?,height=?,duration=?,fps=? WHERE id=?" :
        original ?
        "INSERT INTO catalog(path,identity,size,modified,kind,width,height,duration,fps,original)"
        " VALUES(?,?,?,?,?,?,?,?,?,(SELECT id FROM catalog WHERE id=? AND identity=? AND size=? AND modified=? AND kind=1))" :
        "INSERT INTO catalog(path,identity,size,modified,kind,width,height,duration,fps) VALUES(?,?,?,?,?,?,?,?,?)");
    if (!q) goto done;
    sqlite3_bind_text16(q,1,s->path,-1,SQLITE_STATIC);
    sqlite3_bind_blob(q,2,&s->stamp,24,SQLITE_STATIC);
    sqlite3_bind_int64(q,3,(int64_t)s->stamp.bytes);
    sqlite3_bind_int64(q,4,(int64_t)s->stamp.modified);
    sqlite3_bind_int(q,5,s->kind);
    sqlite3_bind_int(q,6,s->width);
    sqlite3_bind_int(q,7,s->height);
    sqlite3_bind_int64(q,8,s->duration);
    sqlite3_bind_int(q,9,s->fps1000);
    if (replace) sqlite3_bind_int64(q,10,replace);
    if (original) {
        // The user can remove or relink the input during a long export.
        // In that case keep the MP4 but leave its source unset.
        sqlite3_bind_int64(q,10,original);
        sqlite3_bind_blob(q,11,stamp,24,SQLITE_STATIC);
        sqlite3_bind_int64(q,12,(int64_t)stamp->bytes);
        sqlite3_bind_int64(q,13,(int64_t)stamp->modified);
    }
    int rc=step(q);
    if (rc==SQLITE_CONSTRAINT) {
        int64_t id=0;
        HRESULT match=wd_store_lookup(db,&s->stamp,&id);
        if (!replace) s->id=id;
        hr=match==S_OK ? WD_E_DUPLICATE : WD_E_MOVED;
        goto done;
    }
    if (rc!=SQLITE_DONE || sqlite3_changes(db)!=1) goto done;
    int64_t id=replace ? replace : sqlite3_last_insert_rowid(db);
    sqlite3_finalize(q);
    q=prepare(db,"INSERT OR REPLACE INTO poster(id,data) VALUES(?,?)");
    if (!q) goto done;
    sqlite3_bind_int64(q,1,id);
    sqlite3_bind_blob(q,2,p->bytes,(int)p->size,SQLITE_STATIC);
    if (step(q)==SQLITE_DONE && (!own || exec(db,"COMMIT"))) {
        s->id=id;
        hr=S_OK;
    }
done:
    sqlite3_finalize(q);
    if (own && FAILED(hr)) exec(db,"ROLLBACK");
    return hr;
}

HRESULT wd_store_add(WdStore *db,WdSource *s,const WdPoster *p,int64_t replace)
{
    return add(db,s,p,replace,0,nullptr);
}

HRESULT wd_store_add_render(WdStore *db,WdSource *copy,const WdPoster *poster,
                            int64_t original,const WdStamp *stamp)
{
    if (original<=0 || !stamp || copy->kind!=WD_VIDEO) return E_INVALIDARG;
    return add(db,copy,poster,0,original,stamp);
}

static bool item(sqlite3_stmt *q,WdItem *out)
{
    const void *key=sqlite3_column_blob(q,2);
    const WCHAR *path=sqlite3_column_text16(q,1);
    if (!key || sqlite3_column_bytes(q,2)!=24 || !path ||
        sqlite3_column_bytes16(q,1)!=(int)(wcslen(path)*2) || wcslen(path)>=WD_PATH) return false;
    *out=(WdItem){.id=sqlite3_column_int64(q,0),.path=_wcsdup(path),
        .kind=(WdKind)sqlite3_column_int(q,5),.width=sqlite3_column_int(q,6),
        .height=sqlite3_column_int(q,7),.duration=sqlite3_column_int64(q,8),
        .fps1000=sqlite3_column_int(q,9),.favorite=sqlite3_column_int(q,10)!=0,
        .original=sqlite3_column_int64(q,11)};
    memcpy(&out->stamp,key,24);
    out->stamp.bytes=(uint64_t)sqlite3_column_int64(q,3);
    out->stamp.modified=(uint64_t)sqlite3_column_int64(q,4);
    return out->path!=nullptr;
}

#define SELECT_ITEM "SELECT id,path,identity,size,modified,kind,width,height,duration,fps,favorite,original FROM catalog "
HRESULT wd_store_get(WdStore *db,int64_t id,WdSource *s)
{
    sqlite3_stmt *q=prepare(db,SELECT_ITEM "WHERE id=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,id);
    WdItem i;
    HRESULT hr=WD_E_MOVED;
    if (step(q)==SQLITE_ROW && item(q,&i)) {
        s->id=id;
        s->stamp=i.stamp;
        s->kind=i.kind;
        s->width=i.width;
        s->height=i.height;
        s->duration=i.duration;
        s->fps1000=i.fps1000;
        wcscpy(s->path,i.path);
        free(i.path);
        hr=S_OK;
    }
    sqlite3_finalize(q);
    return hr;
}

HRESULT wd_store_original(WdStore *db,int64_t copy,int64_t *original)
{
    *original=0;
    sqlite3_stmt *q=prepare(db,"SELECT original FROM catalog WHERE id=? AND kind=1");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,copy);
    int rc=step(q);
    if (rc==SQLITE_ROW) *original=sqlite3_column_int64(q,0);
    sqlite3_finalize(q);
    if (rc!=SQLITE_ROW && rc!=SQLITE_DONE) return WD_E_STORE;
    return *original>0 ? S_OK : WD_E_LIST;
}

HRESULT wd_store_catalog(WdStore *db,WdCatalog *catalog)
{
    WdCatalog out={};
    int capacity=0,rc;
    sqlite3_stmt *q=prepare(db,SELECT_ITEM "ORDER BY id DESC");
    while ((rc=step(q))==SQLITE_ROW) {
        if (out.count>=capacity) {
            if (capacity>=1048576) break;
            capacity=capacity ? 2*capacity : 64;
            WdItem *next=realloc(out.items,(size_t)capacity*sizeof(*next));
            if (!next) break;
            out.items=next;
        }
        if (!item(q,&out.items[out.count])) break;
        out.count++;
    }
    sqlite3_finalize(q);
    if (rc!=SQLITE_DONE) {
        wd_catalog_free(&out);
        return WD_E_STORE;
    }
    *catalog=out;
    return S_OK;
}

void wd_catalog_free(WdCatalog *catalog)
{
    for (int i=0;i<catalog->count;i++) free(catalog->items[i].path);
    free(catalog->items);
    *catalog=(WdCatalog){};
}

HRESULT wd_store_poster(WdStore *db,int64_t id,WdImage *image)
{
    sqlite3_stmt *q=prepare(db,"SELECT data FROM poster WHERE id=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,id);
    HRESULT hr=WD_E_STORE;
    if (step(q)==SQLITE_ROW) {
        const void *data=sqlite3_column_blob(q,0);
        hr=wd_poster_read(data,(UINT)sqlite3_column_bytes(q,0),image);
    }
    sqlite3_finalize(q);
    return hr;
}

HRESULT wd_store_favorite(WdStore *db,int64_t id,bool favorite)
{
    sqlite3_stmt *q=prepare(db,"UPDATE catalog SET favorite=? WHERE id=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int(q,1,favorite);
    sqlite3_bind_int64(q,2,id);
    bool ok=step(q)==SQLITE_DONE && sqlite3_changes(db)==1;
    sqlite3_finalize(q);
    return ok ? S_OK : WD_E_STORE;
}

HRESULT wd_store_delete(WdStore *db,int64_t id)
{
    sqlite3_stmt *q=prepare(db,"DELETE FROM catalog WHERE id=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,id);
    int rc=step(q);
    sqlite3_finalize(q);
    if (rc==SQLITE_CONSTRAINT) return WD_E_ACTIVE;
    return rc==SQLITE_DONE && sqlite3_changes(db)==1 ? S_OK : WD_E_STORE;
}

HRESULT wd_store_assign(WdStore *db,const WCHAR *key,WdAssignment a)
{
    if (!key[0]) return WD_E_DISPLAY;
    sqlite3_stmt *q=prepare(db,a.id ?
        "INSERT OR REPLACE INTO assignment(display,asset,fit,matte) VALUES(?,?,?,?)" :
        "DELETE FROM assignment WHERE display=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_text16(q,1,key,-1,SQLITE_STATIC);
    if (a.id) {
        sqlite3_bind_int64(q,2,a.id);
        sqlite3_bind_int(q,3,a.fit);
        sqlite3_bind_int(q,4,(int)a.matte);
    }
    int rc=step(q);
    sqlite3_finalize(q);
    return rc==SQLITE_DONE ? S_OK : WD_E_STORE;
}

WdAssignment wd_store_assignment(WdStore *db,const WCHAR *key)
{
    WdAssignment a={};
    sqlite3_stmt *q=prepare(db,"SELECT asset,fit,matte FROM assignment WHERE display=?");
    if (q) {
        sqlite3_bind_text16(q,1,key,-1,SQLITE_STATIC);
        if (step(q)==SQLITE_ROW)
            a=(WdAssignment){sqlite3_column_int64(q,0),(WdFit)sqlite3_column_int(q,1),
                             (COLORREF)sqlite3_column_int(q,2)};
        sqlite3_finalize(q);
    }
    return a;
}

HRESULT wd_store_settings(WdStore *db,WdSettings s)
{
    sqlite3_stmt *q=prepare(db,"UPDATE settings SET preset=?,fps=?,covered=?,battery=?,gpu=?,sound=?,"
                              "volume=?,speaker=?,unload_seconds=?,fade_ms=?,update_mode=?,sync_hidden=? WHERE id=1");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int(q,1,s.preset);
    sqlite3_bind_int(q,2,s.fps);
    sqlite3_bind_int(q,3,s.pause_covered);
    sqlite3_bind_int(q,4,s.pause_battery);
    sqlite3_bind_int(q,5,s.gpu);
    sqlite3_bind_int(q,6,s.sound);
    sqlite3_bind_int64(q,7,s.volume);
    sqlite3_bind_int64(q,8,s.speaker);
    sqlite3_bind_int64(q,9,s.unload_seconds);
    sqlite3_bind_int64(q,10,s.fade_ms);
    sqlite3_bind_int(q,11,s.updates);
    sqlite3_bind_int(q,12,s.sync_hidden);
    int rc=step(q);
    sqlite3_finalize(q);
    return rc==SQLITE_DONE ? S_OK : WD_E_STORE;
}

WdSettings wd_store_prefs(WdStore *db)
{
    WdSettings s=wd_defaults();
    sqlite3_stmt *q=prepare(db,"SELECT preset,fps,covered,battery,gpu,sound,volume,speaker,unload_seconds,"
                              "fade_ms,update_mode,sync_hidden "
                              "FROM settings WHERE id=1");
    if (step(q)==SQLITE_ROW) {
        s.preset=(WdPreset)sqlite3_column_int(q,0);
        s.fps=sqlite3_column_int(q,1);
        s.pause_covered=sqlite3_column_int(q,2)!=0;
        s.pause_battery=sqlite3_column_int(q,3)!=0;
        s.gpu=(WdGpuMode)sqlite3_column_int(q,4);
        s.sound=sqlite3_column_int(q,5)!=0;
        s.volume=(unsigned)sqlite3_column_int(q,6);
        s.speaker=(unsigned)sqlite3_column_int(q,7);
        s.unload_seconds=(unsigned)sqlite3_column_int(q,8);
        s.fade_ms=(unsigned)sqlite3_column_int(q,9);
        s.updates=(WdUpdateMode)sqlite3_column_int(q,10);
        s.sync_hidden=sqlite3_column_int(q,11)!=0;
    }
    sqlite3_finalize(q);
    s.autostart=wd_autostart_enabled();
    return s;
}

int64_t wd_store_next(WdStore *db,int64_t current,bool favorites)
{
    sqlite3_stmt *q=prepare(db,"SELECT id FROM catalog WHERE (?=0 OR favorite=1) ORDER BY (id>?) DESC,id LIMIT 1");
    if (!q) return 0;
    sqlite3_bind_int(q,1,favorites);
    sqlite3_bind_int64(q,2,current);
    int64_t id=step(q)==SQLITE_ROW ? sqlite3_column_int64(q,0) : 0;
    sqlite3_finalize(q);
    return id;
}

static const WCHAR run_key[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool startup_line(WCHAR *cmd)
{
    if (GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)) return false;
    WCHAR *exe=malloc(WD_PATH*sizeof(WCHAR));
    bool ok=exe && wd_sibling(exe,L"WallpaperDesk.exe") && wcslen(exe)+10<MAX_PATH;
    if (ok) swprintf(cmd,MAX_PATH,L"\"%ls\" --tray",exe);
    free(exe);
    return ok;
}

bool wd_autostart_enabled(void)
{
    WCHAR expected[MAX_PATH],value[MAX_PATH];
    DWORD size=sizeof(value);
    return startup_line(expected) &&
        RegGetValueW(HKEY_CURRENT_USER,run_key,WD_ID,RRF_RT_REG_SZ,nullptr,value,&size)==ERROR_SUCCESS &&
        !_wcsicmp(expected,value);
}

bool wd_autostart(bool enabled)
{
    WCHAR cmd[MAX_PATH];
    if (!startup_line(cmd)) return false;
    if (!enabled) {
        if (!wd_autostart_enabled()) return true;
        return RegDeleteKeyValueW(HKEY_CURRENT_USER,run_key,WD_ID)==ERROR_SUCCESS;
    }
    return RegSetKeyValueW(HKEY_CURRENT_USER,run_key,WD_ID,REG_SZ,cmd,
                           (DWORD)((wcslen(cmd)+1)*sizeof(WCHAR)))==ERROR_SUCCESS;
}
