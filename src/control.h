#pragma once
#include "child.h"
#include "desktop.h"
#include "ipc.h"

typedef struct {
    WdPlaylist list;
    WdSequence sequence;
    WdTimer timer;
    int daily, direction;
    unsigned tried;
    bool ended, preserve;
} Show;

typedef struct {
    Show *active, *queued;
    WdAssignment saved, wanted;
    WdKind kind, next_kind;
    WdChild player, stage;
    WdDecision decision;
    uint64_t retry_at;
    unsigned failures;
    HRESULT error;
    bool broken, pending;
} Slot;

typedef struct {
    WdLayout mode;
    int64_t id;
    int owner;
    unsigned members;
    WdDecision decision;
} Link;

typedef struct {
    WdDecision choice;
    unsigned run,retain;
} Route;

typedef struct {
    Slot slots[WD_MAX_OUTPUTS];
    Link links[WD_MAX_OUTPUTS];
    WdBinding rows[WD_MAX_OUTPUTS];
    unsigned mask;
    int64_t profile;
    bool temporary;
} LayoutChange;

typedef struct {
    HWND window;
    HANDLE job, library;
    WdServer *server;
    WdStore *db;
    WdSettings prefs;
    WdManual manual;
    WdOutput displays[WD_MAX_OUTPUTS];
    Slot slots[WD_MAX_OUTPUTS];
    Link links[WD_MAX_OUTPUTS];
    LayoutChange *change;
    int64_t temporary;
    bool covered[WD_MAX_OUTPUTS], fullscreen;
    int count, total;
    unsigned topology;
    bool headless, safe, locked, disconnected, sleeping, display_off, battery, saver;
    bool ending, refresh, rescan, hook_pending, reveal_library;
    UINT taskbar;
    HPOWERNOTIFY power[3];
    HWINEVENTHOOK hooks[6];
    HICON icon;
} Controller;

extern Controller app;

static inline bool owner(int i) { return app.links[i].owner==i; }

void wd_links(Link *links,const WdBinding *rows,int count);
WdBinding wd_binding(int i);
Route wd_route_for(Link *links,int i,WdKind kind,bool assigned,uint64_t now,bool record);
HRESULT wd_stage(int i,Slot *slot,Link *links,WdAssignment a,unsigned run);
HRESULT wd_group_write(int i,WdAssignment a,const Show *show);
unsigned wd_group_volume(unsigned run);
void wd_reset_slot(Slot *slot);
void wd_clear_stage(Slot *slot);
bool wd_failed(WdChild *child,HRESULT *hr);
HRESULT wd_show_load(WdPlayback playing,int64_t asset,Show **out);
void wd_show_start(Slot *slot);

HRESULT wd_layout_request(const WdCommand *c,bool temporary);
void wd_layout_cancel(HRESULT reason);
void wd_layout_pump(uint64_t now);
