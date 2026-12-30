#pragma once
#include "store.h"
#include "win_update.h"

#define WD_NOTIFY (WM_APP+10)
#define WD_LIBRARY L"WallpaperDesk.Library"
#define WD_CONTROLLER L"WallpaperDesk.Controller"

typedef enum {
    WD_STATUS, WD_OPEN, WD_SET, WD_CLEAR, WD_GLOBAL, WD_PREFS, WD_NEXT,
    WD_REFRESH, WD_QUIT, WD_SAFE, WD_CANCEL, WD_PLAY_LIST, WD_STOP_LIST, WD_PREVIOUS,
    WD_LIST_CHANGED, WD_CLEAR_ALL, WD_GROUP, WD_PROFILE, WD_BINDINGS,
    WD_CHECK_UPDATES, WD_DOWNLOAD_UPDATE, WD_INSTALL_UPDATE, WD_LATER_UPDATE
} WdOperation;

typedef struct {
    WdOperation op;
    int index;
    unsigned topology;
    WdAssignment asset;
    WdSettings prefs;
    WdManual manual;
    WdLayout layout;
    unsigned members;
    bool list;
} WdCommand;

typedef struct {
    WCHAR label[128];
    WdRect bounds;
    WdAssignment asset;
    int64_t pending;
    WdReason reason;
    WdReaction rule;
    HRESULT error;
    DWORD pid;
    unsigned vendor, device;
    WdCodec codec;
    int64_t playlist, queued_list;
    unsigned position, steps;
    uint64_t remaining;
    bool ended;
    WdSound sound;
    HRESULT sound_error;
    uint64_t audio_frames;
    int64_t frames, requests, first_us;
    uint64_t media_ms, start_ms;
    int64_t incoming;
    DWORD incoming_pid;
    unsigned overlap_ms, opacity, gain, incoming_gain;
    uint64_t incoming_frames, incoming_audio, incoming_ms, incoming_prepare_ms;
    bool covered, primary, available;
    WdLayout layout;
    unsigned members;
} WdScreen;

typedef struct {
    HRESULT result;
    WdManual manual;
    WdSettings prefs;
    DWORD pid;
    unsigned topology;
    int count, total;
    bool safe, battery, locked;
    unsigned switching;
    int64_t temporary, rule_id;
    unsigned key_conflicts;
    WdUpgradeView update;
    bool deferred;
    WdScreen screen[WD_MAX_OUTPUTS];
} WdStatus;

typedef struct WdServer WdServer;
typedef void (*WdHandler)(const WdCommand *request, WdStatus *response);

HRESULT wd_call(WdCommand command, WdStatus *reply);
WdServer *wd_server_open(WdHandler handler);
HANDLE wd_server_event(WdServer *server);
uint64_t wd_server_timeout(WdServer *server);
void wd_server_pump(WdServer *server);
void wd_server_close(WdServer *server);
bool wd_command_valid(const WdCommand *command);
