#include "bindings.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>

static_assert(WD_RULE_COUNT==5 && WD_KEY_COUNT==12);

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

static bool executable(const WCHAR *target)
{
    if (!target || !*target || wcslen(target)>=WD_PATH || wcspbrk(target,L"<>\"|?*/")) return false;
    bool drive=((target[0]>=L'a' && target[0]<=L'z') || (target[0]>=L'A' && target[0]<=L'Z')) &&
        target[1]==L':' && target[2]==L'\\';
    if (wcschr(target+(drive ? 2 : 0),L':') || target[0]==L' ') return false;
    const WCHAR *part=target;
    if (drive) part+=3;
    else if (target[0]==L'\\' && target[1]==L'\\') {
        part+=2;
        const WCHAR *server=wcschr(part,L'\\');
        if (!server || !wcschr(server+1,L'\\')) return false;
    } else if (wcschr(part,L'\\')) return false;
    for (const WCHAR *p=part;;p++) {
        if (*p==L'\\' || !*p) {
            if (p==part || p[-1]==L'.' || p[-1]==L' ') return false;
            if (!*p) break;
            part=p+1;
        } else if (*p<32) return false;
    }
    return true;
}

const WdRule *wd_rule_match(const WdBindings *b,const WCHAR *path)
{
    if (!b || !b->count || !path || !*path) return nullptr;
    const WCHAR *name=wd_basename(path);
    const WdRule *fallback=nullptr;
    // The full path always wins. For equal specificity the first enabled
    // entry in the user's list wins. Never infer a name from a window title.
    for (unsigned i=0;i<b->count;i++) {
        const WdRule *r=&b->rules[i];
        if (!r->enabled) continue;
        if (wcschr(r->target,L'\\')) {
            if (CompareStringOrdinal(r->target,-1,path,-1,TRUE)==CSTR_EQUAL) return r;
        } else if (!fallback && CompareStringOrdinal(r->target,-1,name,-1,TRUE)==CSTR_EQUAL) fallback=r;
    }
    return fallback;
}

void wd_bindings_free(WdBindings *b)
{
    if (!b) return;
    for (unsigned i=0;i<b->count;i++) free((void *)b->rules[i].target);
    *b=(WdBindings){};
}

static bool supported_key(unsigned k)
{
    return (k>='0' && k<='9') || (k>='A' && k<='Z') ||
           (k>=VK_F1 && k<=VK_F24 && k!=VK_F12);
}

bool wd_key_valid(const WdShortcut *k)
{
    if (!k || k->id<0 || k->profile<0 || !supported_key(k->key) ||
        (unsigned)k->action>=WD_KEY_COUNT || k->screen>=WD_MAX_OUTPUTS ||
        ((k->action==WD_KEY_PROFILE)!=(k->profile!=0))) return false;
    if (k->screen && k->action!=WD_KEY_NEXT && k->action!=WD_KEY_PREVIOUS) return false;
    // Reserve normal typing, Shift-only combinations and system shortcuts.
    if (!(k->mods&(MOD_CONTROL|MOD_ALT)) || (k->mods&~(MOD_SHIFT|MOD_CONTROL|MOD_ALT))) return false;
    if (k->mods==MOD_ALT && k->key==VK_F4) return false;
    return true;
}

bool wd_key_parse(const WCHAR *text,WdShortcut *key)
{
    if (!text || !key || !*text || wcslen(text)>=40) return false;
    unsigned modifiers=0,k=0;
    for (;;) {
        const WCHAR *plus=wcschr(text,L'+');
        if (!plus) break;
        size_t n=(size_t)(plus-text);
        unsigned flag=n==4 && !_wcsnicmp(text,L"ctrl",n) ? MOD_CONTROL :
            n==3 && !_wcsnicmp(text,L"alt",n) ? MOD_ALT :
            n==5 && !_wcsnicmp(text,L"shift",n) ? MOD_SHIFT : 0;
        if (!flag || (modifiers&flag)) return false;
        modifiers|=flag;
        text=plus+1;
    }
    if (!*text) return false;
    if (!text[1]) k=*text>=L'a' && *text<=L'z' ? *text-32 : *text;
    else if ((*text==L'f' || *text==L'F') && text[1]!=L'0' && wcslen(text)<=3 &&
             wcsspn(text+1,L"0123456789")==wcslen(text+1)) {
        unsigned n=wcstoul(text+1,nullptr,10);
        if (!n || n>24) return false;
        k=VK_F1+n-1;
    }
    WdShortcut candidate=*key;
    candidate.mods=modifiers;
    candidate.key=k;
    if (!wd_key_valid(&candidate)) return false;
    *key=candidate;
    return true;
}

bool wd_key_format(const WdShortcut *k,WCHAR *text,size_t cap)
{
    if (!k || !text || !cap || !wd_key_valid(k)) return false;
    WCHAR code[12]={};
    if (k->key>=VK_F1) swprintf(code,WD_LEN(code),L"F%u",k->key-VK_F1+1);
    else code[0]=(WCHAR)k->key;
    int n=swprintf(text,cap,L"%ls%ls%ls%ls",k->mods&MOD_CONTROL ? L"Ctrl+" : L"",
                   k->mods&MOD_ALT ? L"Alt+" : L"",k->mods&MOD_SHIFT ? L"Shift+" : L"",code);
    return n>0 && (size_t)n<cap;
}

HRESULT wd_bindings(WdStore *db,WdBindings *b)
{
    if (!b || !db) return E_INVALIDARG;
    *b=(WdBindings){};
    if (!execute(db,"BEGIN")) return WD_E_STORE;
    HRESULT hr=S_OK;
    sqlite3_stmt *q=prepare(db,"SELECT id,target,reaction,profile,enabled FROM app_rule ORDER BY rank,id");
    if (!q) return finish(db,WD_E_STORE);
    int rc;
    while ((rc=sqlite3_step(q))==SQLITE_ROW) {
        const WCHAR *target=sqlite3_column_text16(q,1);
        if (b->count>=WD_RULES || !executable(target) ||
            wcslen(target)*sizeof(WCHAR)!=(size_t)sqlite3_column_bytes16(q,1)) { hr=WD_E_STORE; break; }
        WdRule *r=&b->rules[b->count++];
        *r=(WdRule){.id=sqlite3_column_int64(q,0),.target=_wcsdup(target),
            .reaction=(WdReaction)sqlite3_column_int(q,2),.profile=sqlite3_column_int64(q,3),
            .enabled=sqlite3_column_int(q,4)!=0};
        if (!r->target) { hr=E_OUTOFMEMORY; break; }
        if (r->id<=0 || r->profile<0 || (unsigned)r->reaction>=WD_RULE_COUNT) { hr=WD_E_STORE; break; }
    }
    if (SUCCEEDED(hr) && rc!=SQLITE_DONE) hr=WD_E_STORE;
    sqlite3_finalize(q);
    if (SUCCEEDED(hr)) {
        q=prepare(db,"SELECT id,mods,keycode,command,screen,profile FROM shortcut ORDER BY id");
        if (!q) hr=WD_E_STORE;
        else {
            while ((rc=sqlite3_step(q))==SQLITE_ROW) {
                if (b->key_count>=WD_KEYS) { hr=WD_E_STORE; break; }
                WdShortcut *k=&b->keys[b->key_count++];
                *k=(WdShortcut){.id=sqlite3_column_int64(q,0),.mods=sqlite3_column_int(q,1),
                    .key=sqlite3_column_int(q,2),.action=(WdKeyAction)sqlite3_column_int(q,3),
                    .screen=sqlite3_column_int(q,4),.profile=sqlite3_column_int64(q,5)};
                if (k->id<=0 || !wd_key_valid(k)) { hr=WD_E_STORE; break; }
            }
            if (rc!=SQLITE_DONE) hr=WD_E_STORE;
        }
        sqlite3_finalize(q);
    }
    hr=finish(db,hr);
    if (FAILED(hr)) wd_bindings_free(b);
    return hr;
}

static HRESULT write_row(WdStore *db,const WdRule *r,const WdShortcut *k,int64_t *result)
{
    int64_t id=k ? k->id : r->id,profile=k ? k->profile : r->profile;
    if (!db || !result || id<0 || profile<0) return E_INVALIDARG;
    if (!execute(db,"BEGIN IMMEDIATE")) return WD_E_STORE;
    if (!id) {
        sqlite3_stmt *count=prepare(db,k ? "SELECT count(*) FROM shortcut" : "SELECT count(*) FROM app_rule");
        int n=count && sqlite3_step(count)==SQLITE_ROW ? sqlite3_column_int(count,0) : -1;
        sqlite3_finalize(count);
        if (n<0 || n>=(k ? WD_KEYS : WD_RULES)) return finish(db,n<0 ? WD_E_STORE : WD_E_TOO_BIG);
    }
    const char *sql;
    if (k) sql=id ?
        "UPDATE shortcut SET mods=?,keycode=?,command=?,screen=?,profile=? WHERE id=?" :
        "INSERT INTO shortcut(mods,keycode,command,screen,profile) VALUES(?,?,?,?,?)";
    else sql=id ?
        "UPDATE app_rule SET target=?,reaction=?,enabled=?,profile=? WHERE id=?" :
        "INSERT INTO app_rule(target,reaction,enabled,profile,rank) "
        "SELECT ?,?,?,?,coalesce(max(rank),0)+1 FROM app_rule";
    sqlite3_stmt *q=prepare(db,sql);
    if (!q) return finish(db,WD_E_STORE);
    if (k) {
        sqlite3_bind_int(q,1,(int)k->mods);
        sqlite3_bind_int(q,2,(int)k->key);
        sqlite3_bind_int(q,3,k->action);
        sqlite3_bind_int(q,4,(int)k->screen);
    } else {
        sqlite3_bind_text16(q,1,r->target,-1,SQLITE_STATIC);
        sqlite3_bind_int(q,2,r->reaction);
        sqlite3_bind_int(q,3,r->enabled);
    }
    if (profile) sqlite3_bind_int64(q,k ? 5 : 4,profile);
    if (id) sqlite3_bind_int64(q,k ? 6 : 5,id);
    int rc=sqlite3_step(q),reason=sqlite3_extended_errcode(db);
    sqlite3_finalize(q);
    HRESULT hr=rc==SQLITE_DONE ? (sqlite3_changes(db) ? S_OK : WD_E_STALE) :
        reason==SQLITE_CONSTRAINT_UNIQUE ? WD_E_DUPLICATE :
        reason==SQLITE_CONSTRAINT_FOREIGNKEY ? WD_E_STALE : WD_E_STORE;
    if (!id) id=sqlite3_last_insert_rowid(db);
    hr=finish(db,hr);
    if (SUCCEEDED(hr)) *result=id;
    return hr;
}

HRESULT wd_rule_write(WdStore *db,const WdRule *r,int64_t *id)
{
    if (!r || (unsigned)r->reaction>=WD_RULE_COUNT || !executable(r->target)) return E_INVALIDARG;
    return write_row(db,r,nullptr,id);
}

HRESULT wd_key_write(WdStore *db,const WdShortcut *k,int64_t *id)
{
    if (!wd_key_valid(k)) return E_INVALIDARG;
    return write_row(db,nullptr,k,id);
}

HRESULT wd_rule_move(WdStore *db,int64_t id,int direction)
{
    if (!db || id<=0 || (direction!=1 && direction!=-1)) return E_INVALIDARG;
    if (!execute(db,"BEGIN IMMEDIATE")) return WD_E_STORE;
    sqlite3_stmt *q=prepare(db,direction>0 ?
        "SELECT a.rank,b.rank FROM app_rule a JOIN app_rule b ON b.rank>a.rank "
        "WHERE a.id=? ORDER BY b.rank ASC LIMIT 1" :
        "SELECT a.rank,b.rank FROM app_rule a JOIN app_rule b ON b.rank<a.rank "
        "WHERE a.id=? ORDER BY b.rank DESC LIMIT 1");
    if (!q) return finish(db,WD_E_STORE);
    sqlite3_bind_int64(q,1,id);
    int rc=sqlite3_step(q);
    if (rc!=SQLITE_ROW) { sqlite3_finalize(q); return finish(db,rc==SQLITE_DONE ? WD_E_REJECT : WD_E_STORE); }
    int64_t a=sqlite3_column_int64(q,0),b=sqlite3_column_int64(q,1);
    sqlite3_finalize(q);
    q=prepare(db,"UPDATE app_rule SET rank=CASE rank WHEN ?1 THEN ?2 ELSE ?1 END WHERE rank IN(?1,?2)");
    if (!q) return finish(db,WD_E_STORE);
    sqlite3_bind_int64(q,1,a);
    sqlite3_bind_int64(q,2,b);
    bool ok=sqlite3_step(q)==SQLITE_DONE && sqlite3_changes(db)==2;
    sqlite3_finalize(q);
    return finish(db,ok ? S_OK : WD_E_STORE);
}

HRESULT wd_binding_remove(WdStore *db,int64_t id,bool keyboard)
{
    if (!db || id<=0) return E_INVALIDARG;
    sqlite3_stmt *q=prepare(db,keyboard ? "DELETE FROM shortcut WHERE id=?" : "DELETE FROM app_rule WHERE id=?");
    if (!q) return WD_E_STORE;
    sqlite3_bind_int64(q,1,id);
    int rc=sqlite3_step(q);
    sqlite3_finalize(q);
    return rc!=SQLITE_DONE ? WD_E_STORE : sqlite3_changes(db) ? S_OK : WD_E_STALE;
}
