#pragma once
#include "child.h"
#include "desktop.h"
#include "ipc.h"
#include "bindings.h"

enum { ID_TRAY=1, WD_HOTKEY_FIRST=0x5600 };

typedef struct {
    WdPlaylist list;
    WdSequence sequence;
    WdTimer timer;
    uint64_t duration;
    int daily, direction, restore_next;
    int64_t marker;
    unsigned tried, restore_intro;
    bool ended, preserve, launch;
} Show;

typedef struct {
    Show *active, *queued;
    WdAssignment saved, wanted;
    WdKind kind, next_kind;
    WdChild player, stage;
    // Cold recovery only, mutually exclusive with player.
    WdChild companion;
    WdBlend blend;
    uint64_t blend_wake, next_media_ms;
    unsigned video_reserve;
    int64_t blend_at;
    bool transition, early;
    WdDecision decision;
    uint64_t retry_at;
    // Volatile playback state belongs only to the current assignment.
    int64_t resume_at;
    WdStamp resume_stamp;
    WdHidden hidden;
    uint64_t hidden_position, hidden_length, hidden_left, seek_ms;
    bool catching_up,hidden_suspended;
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
    HANDLE job, library, library_start, library_result;
    WPARAM library_page;
    HANDLE updater, cancel_update;
    WdUpgrade upgrade,transfer;
    uint64_t check_at;
    bool user_check;
    WdServer *server;
    WdStore *db;
    WdSettings prefs;
    WdManual manual;
    WdOutput displays[WD_MAX_OUTPUTS];
    Slot slots[WD_MAX_OUTPUTS];
    Link links[WD_MAX_OUTPUTS];
    LayoutChange *change;
    int64_t temporary, rule_id, desired_profile;
    WdBindings bindings;
    WdReaction reactions[WD_MAX_OUTPUTS];
    unsigned key_conflicts, registered;
    bool profile_failed, restore_base;
    int64_t signin;
    int appearance;
    bool covered[WD_MAX_OUTPUTS], fullscreen;
    int count, total;
    unsigned topology;
    bool headless, safe, locked, disconnected, sleeping, display_off, battery, saver;
    bool ending, refresh, rescan, hook_pending;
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
bool wd_show_media(Show *show,const WdSource *source);
void wd_show_start(Slot *slot);

HRESULT wd_layout_request(const WdCommand *c,bool temporary);
void wd_layout_cancel(HRESULT reason);
void wd_layout_pump(uint64_t now);
HRESULT wd_base_edit(const WdCommand *command);
void wd_rule_select(const WCHAR *path,unsigned mask);
void wd_foreground(void);
void wd_rule_apply(void);
HRESULT wd_controls_load(void);
void wd_controls_close(void);
void wd_hotkey(WPARAM id,LPARAM chord);
void wd_dispatch(const WdCommand *command,WdStatus *reply);
void wd_refresh(void);
HRESULT wd_upgrade_command(WdOperation op,bool user);
void wd_upgrade_schedule(void);
void wd_upgrade_tick(void);
void wd_upgrade_result(void);
void wd_upgrade_end(void);
