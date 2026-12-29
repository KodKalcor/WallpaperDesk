#pragma once
#include "store.h"

enum { WD_RULES=128, WD_KEYS=32 };

typedef struct {
    int64_t id,profile;
    const WCHAR *target;
    WdReaction reaction;
    bool enabled;
} WdRule;

typedef enum {
    WD_KEY_TOGGLE, WD_KEY_PAUSE, WD_KEY_AUTO, WD_KEY_UNLOAD, WD_KEY_NEXT, WD_KEY_PREVIOUS,
    WD_KEY_MUTE, WD_KEY_QUIETER, WD_KEY_LOUDER, WD_KEY_PROFILE, WD_KEY_LIBRARY, WD_KEY_STATUS,
    WD_KEY_COUNT
} WdKeyAction;

typedef struct {
    int64_t id,profile;
    unsigned mods,key,screen;
    WdKeyAction action;
} WdShortcut;

typedef struct {
    WdRule rules[WD_RULES];
    WdShortcut keys[WD_KEYS];
    unsigned count,key_count;
} WdBindings;

HRESULT wd_bindings(WdStore *db,WdBindings *out);
void wd_bindings_free(WdBindings *bindings);
const WdRule *wd_rule_match(const WdBindings *bindings,const WCHAR *path);
HRESULT wd_rule_write(WdStore *db,const WdRule *item,int64_t *id);
HRESULT wd_rule_move(WdStore *db,int64_t id,int direction);
HRESULT wd_binding_remove(WdStore *db,int64_t id,bool keyboard);
bool wd_key_valid(const WdShortcut *key);
HRESULT wd_key_write(WdStore *db,const WdShortcut *item,int64_t *id);
bool wd_key_parse(const WCHAR *text,WdShortcut *key);
bool wd_key_format(const WdShortcut *key,WCHAR *text,size_t cap);
