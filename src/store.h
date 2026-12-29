#pragma once
#include "image.h"

typedef struct sqlite3 WdStore;
typedef struct {
    int64_t id;
    WdFit fit;
    COLORREF matte;
} WdAssignment;

typedef struct {
    int64_t id, duration;
    WdStamp stamp;
    WCHAR *path;
    WdKind kind;
    int width, height, fps1000;
    bool favorite, missing;
} WdItem;

typedef struct { WdItem *items; int count; } WdCatalog;

WdStore *wd_store_open(void);
void wd_store_close(WdStore *db);
HRESULT wd_store_add(WdStore *db, WdSource *src, const WdPoster *poster, int64_t replace);
HRESULT wd_store_lookup(WdStore *db, const WdStamp *stamp, int64_t *id);
HRESULT wd_store_get(WdStore *db, int64_t id, WdSource *src);
HRESULT wd_store_poster(WdStore *db, int64_t id, WdImage *image);
HRESULT wd_store_catalog(WdStore *db, WdCatalog *catalog);
void wd_catalog_free(WdCatalog *catalog);
HRESULT wd_store_favorite(WdStore *db, int64_t id, bool favorite);
HRESULT wd_store_delete(WdStore *db, int64_t id);
HRESULT wd_store_assign(WdStore *db, const WCHAR *key, WdAssignment a);
WdAssignment wd_store_assignment(WdStore *db, const WCHAR *key);
HRESULT wd_store_settings(WdStore *db, WdSettings s);
WdSettings wd_store_prefs(WdStore *db);
int64_t wd_store_next(WdStore *db, int64_t current, bool favorites);
bool wd_autostart_enabled(void);
bool wd_autostart(bool enabled);
