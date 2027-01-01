#pragma once
#include "image.h"
#include "playlist.h"

typedef struct sqlite3 WdStore;
typedef struct {
    int64_t id;
    WdFit fit;
    COLORREF matte;
} WdAssignment;

typedef struct {
    int64_t id, duration, original;
    WdStamp stamp;
    WCHAR *path;
    WdKind kind;
    int width, height, fps1000;
    bool favorite, missing;
} WdItem;

typedef struct { WdItem *items; int count; } WdCatalog;

enum { WD_SET_NAME=97, WD_LISTS=256 };
typedef struct {
    int64_t id, revision;
    WCHAR name[WD_SET_NAME];
    WdOrder mode;
    unsigned count;
    WdTrigger trigger;
} WdListInfo;
typedef struct {
    WdListInfo info;
    WdStep steps[WD_STEPS];
    uint64_t media_ms[WD_STEPS]; // read-only durations from the catalog
} WdPlaylist;
typedef struct { WdListInfo *items; unsigned count; } WdLists;
typedef struct {
    int64_t id, revision;
    int position;
    uint32_t seed;
    int64_t marker;
} WdPlayback;

typedef struct {
    WdAssignment asset;
    WdPlayback playing;
    WdLayout mode;
    int64_t group;
} WdBinding;

typedef struct {
    int64_t id;
    WCHAR name[WD_SET_NAME];
    unsigned screens;
} WdProfile;

typedef struct { WdProfile *items; unsigned count; } WdProfiles;

int64_t wd_group_id(void);
HRESULT wd_layout_read(WdStore *db,const WdOutput *outputs,int count,int64_t profile,
                       WdBinding *rows,unsigned *mask);
HRESULT wd_layout_write(WdStore *db,const WdOutput *outputs,int count,
                        const WdBinding *rows,unsigned mask);
HRESULT wd_profiles(WdStore *db,WdProfiles *out);
void wd_profiles_free(WdProfiles *out);
HRESULT wd_profile_save(WdStore *db,const WCHAR *name,const WdOutput *outputs,int count,int64_t *id);
HRESULT wd_profile_delete(WdStore *db,int64_t id);

WdStore *wd_store_open(void);
WdStore *wd_store_open_result(HRESULT *result);
HRESULT wd_lists(WdStore *db,WdLists *out);
void wd_lists_free(WdLists *out);
HRESULT wd_list_load(WdStore *db,int64_t id,WdPlaylist *list);
HRESULT wd_list_save(WdStore *db,WdPlaylist *list);
HRESULT wd_list_restore(WdStore *db,const WdPlaylist *list,unsigned index,int64_t original);
HRESULT wd_list_delete(WdStore *db,int64_t id,int64_t revision);
HRESULT wd_list_play(WdStore *db,const WCHAR *key,WdAssignment a,WdPlayback playing);
WdPlayback wd_list_playing(WdStore *db,const WCHAR *key);
void wd_store_close(WdStore *db);
HRESULT wd_store_add(WdStore *db, WdSource *src, const WdPoster *poster, int64_t replace);
HRESULT wd_store_add_render(WdStore *db,WdSource *copy,const WdPoster *poster,
                            int64_t original,const WdStamp *stamp);
HRESULT wd_store_lookup(WdStore *db, const WdStamp *stamp, int64_t *id);
HRESULT wd_store_get(WdStore *db, int64_t id, WdSource *src);
HRESULT wd_store_original(WdStore *db,int64_t copy,int64_t *original);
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
