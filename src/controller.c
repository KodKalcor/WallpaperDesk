#include "child.h"
#include "desktop.h"
#include "ipc.h"
#include <shellapi.h>
#include <wtsapi32.h>
#include <stdio.h>
#include <stdlib.h>

enum { TRAY_MESSAGE=WM_APP+1, REFRESH=WM_APP+2, ID_TRAY=1, TIMER_WINDOWS=2,
       TIMER_CLOSE=3, TIMER_DISPLAY=4, TIMER_EXPLORER=5, SHELL_ICON=101,
       MENU_OPEN=1, MENU_NEXT, MENU_HOLD, MENU_AUTO, MENU_UNLOAD, MENU_EXIT, MENU_SOUND };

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
    HWND window;
    HANDLE job, library;
    WdServer *server;
    WdStore *db;
    WdSettings prefs;
    WdManual manual;
    WdOutput displays[WD_MAX_OUTPUTS];
    Slot slots[WD_MAX_OUTPUTS];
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
static Controller app;

static const GUID savings={0xe00958c0,0xc213,0x4ace,{0xac,0x77,0xfe,0xcc,0xed,0x2e,0xee,0xa5}};

static bool inactive(void)
{
    return app.locked || app.disconnected || app.sleeping || app.display_off;
}
static void power(void)
{
    SYSTEM_POWER_STATUS status;
    if (GetSystemPowerStatus(&status)) {
        app.battery=status.ACLineStatus==0;
        app.saver=status.SystemStatusFlag!=0;
    }
}

static void tray(DWORD mode)
{
    if (app.headless) return;
    NOTIFYICONDATAW data={.cbSize=sizeof(data),.hWnd=app.window,.uID=ID_TRAY,
        .uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP|NIF_SHOWTIP,.uCallbackMessage=TRAY_MESSAGE,.hIcon=app.icon};
    const WCHAR *mode_text=app.safe ? L"Безопасный запуск" : app.manual==WD_PAUSE ? L"Пауза" :
                           app.manual==WD_UNLOAD ? L"Выгружено" : L"Автоматически";
    swprintf(data.szTip,WD_LEN(data.szTip),L"WallpaperDesk · %ls",mode_text);
    if (Shell_NotifyIconW(mode,&data) && mode==NIM_ADD) {
        data.uVersion=NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION,&data);
    }
}

static HWND library_window(void)
{
    if (!app.library) return nullptr;
    HWND w=nullptr;
    DWORD pid,owner=GetProcessId(app.library);
    while ((w=FindWindowExW(nullptr,w,WD_LIBRARY,nullptr)))
        if (GetWindowThreadProcessId(w,&pid) && pid==owner) return w;
    return nullptr;
}

static void notify(void)
{
    HWND w=library_window();
    if (w) PostMessageW(w,WD_NOTIFY,0,0);
}

static HRESULT library(void)
{
    if (app.library && WaitForSingleObject(app.library,0)==WAIT_OBJECT_0) {
        CloseHandle(app.library);
        app.library=nullptr;
    }
    if (!app.library && !wd_spawn(L"DeskLibrary.exe",L"--library",app.job,nullptr,0,&app.library))
        return WD_E_CRASH;
    AllowSetForegroundWindow(GetProcessId(app.library));
    HWND w=library_window();
    if (w) PostMessageW(w,WD_NOTIFY,1,0);
    return S_OK;
}

static void clear_stage(Slot *s)
{
    wd_child_close(&s->stage,false);
    free(s->queued);
    s->queued=nullptr;
    s->pending=false;
    s->wanted=(WdAssignment){};
}

static void reset_slot(Slot *s)
{
    clear_stage(s);
    wd_child_close(&s->player,false);
    free(s->active);
    *s=(Slot){};
}

static HRESULT begin_list(int i,WdPlayback playing);
static HRESULT move_list(int i,int direction);
static void playlist_tick(int i,uint64_t now);
static void reject_step(Slot *s,HRESULT hr);

static void failure(Slot *s,HRESULT hr,bool changing)
{
    if (changing && s->queued) {
        reject_step(s,hr);
        return;
    }
    clear_stage(s);
    s->error=FAILED(hr) ? hr : WD_E_CRASH;
    if (changing) return; // A rejected replacement cannot invalidate the previous assignment.
    wd_child_close(&s->player,false);
    if (++s->failures>=3 || hr==WD_E_MOVED || hr==WD_E_VIDEO || hr==WD_E_DECODER ||
        hr==WD_E_FORMAT || hr==WD_E_TOO_BIG) s->broken=true;
    else s->retry_at=GetTickCount64()+WD_RETRY_MS;
}

static void restore(int index)
{
    Slot *s=&app.slots[index];
    reset_slot(s);
    s->saved=wd_store_assignment(app.db,app.displays[index].key);
    if (s->saved.id) {
        WdSource *source=calloc(1,sizeof(*source));
        if (source && SUCCEEDED(wd_store_get(app.db,s->saved.id,source))) s->kind=source->kind;
        else { s->broken=true; s->error=WD_E_MOVED; }
        free(source);
        WdPlayback playing=wd_list_playing(app.db,app.displays[index].key);
        if (playing.id) {
            HRESULT hr=begin_list(index,playing);
            if (FAILED(hr)) s->error=hr;
        }
    }
}

static void topology(bool force)
{
    WdOutput fresh[WD_MAX_OUTPUTS]={};
    int total=wd_outputs(fresh);
    int count=total<WD_MAX_OUTPUTS ? total : WD_MAX_OUTPUTS;
    bool changed=total!=app.total || memcmp(fresh,app.displays,sizeof(fresh));
    if (changed || force) {
        for (int i=0;i<app.count;i++) reset_slot(&app.slots[i]);
        app.total=total;
        app.count=count;
        app.topology++;
        memcpy(app.displays,fresh,sizeof(fresh));
        for (int i=0;i<count;i++) restore(i);
    }
    app.rescan=true;
}

static HRESULT launch(int i,Slot *s,WdAssignment a)
{
    WdSource *source=calloc(1,sizeof(*source));
    if (!source) return E_OUTOFMEMORY;
    HRESULT hr=wd_store_get(app.db,a.id,source);
    if (SUCCEEDED(hr)) {
        WdLaunch o={.mode=app.headless ? WD_MODE_TEST : WD_MODE_DESKTOP,
            .bounds=app.displays[i].bounds,.fit=a.fit,.matte=a.matte,.fps=wd_limit(app.prefs),.gpu=app.prefs.gpu};
        hr=wd_child_open(&s->stage,app.job,source,o);
    }
    free(source);
    return hr;
}

static WdDecision decide(int i,WdKind kind,bool assigned,uint64_t now,uint64_t deadline)
{
    WdFacts facts={.kind=kind,.manual=app.manual,.assigned=assigned,.online=app.displays[i].key[0]!=0,
        .locked=inactive() || app.safe,.covered=app.covered[i],.battery=app.battery,
        .saver=app.saver,.fullscreen=app.fullscreen,.prefs=app.prefs};
    return wd_decide(&facts,now,deadline);
}

static bool failed(WdChild *c,HRESULT *hr)
{
    if (!c->process) return false;
    LONG state=c->shared->state;
    if (state!=WD_FAILED && state!=WD_FINISHED && WaitForSingleObject(c->process,0)==WAIT_TIMEOUT)
        return false;
    *hr=state==WD_FAILED ? c->shared->result : WD_E_CRASH;
    if (*hr==WD_E_CRASH) {
        DWORD code=0;
        GetExitCodeProcess(c->process,&code);
        if (code==0xc0000135u) *hr=WD_E_DECODER;
    }
    return true;
}

static unsigned volume_for(int i)
{
    return app.prefs.sound && app.prefs.speaker==(unsigned)i ? app.prefs.volume : 0;
}

static void reconcile(int i,uint64_t now)
{
    Slot *s=&app.slots[i];
    int fps=wd_limit(app.prefs);
    WdDecision old=decide(i,s->kind,s->saved.id!=0,now,s->decision.deadline);
    WdDecision goal=s->pending ? decide(i,s->next_kind,true,now,0) : old;
    s->decision=old;
    HRESULT hr;
    if (s->player.process) {
        if (old.action==WD_RELEASE) wd_child_close(&s->player,false);
        else if (failed(&s->player,&hr)) {
            if (s->pending) wd_child_close(&s->player,false);
            else failure(s,hr,false);
        } else {
            if (s->kind==WD_VIDEO) wd_child_volume(&s->player,old.action==WD_RUN ? volume_for(i) : 0);
            wd_child_control(&s->player,old.action==WD_RUN ? WD_SHOW : WD_FREEZE,fps);
            if (now-s->player.started>60000) s->failures=0;
        }
    }

    bool needed=s->pending || (s->saved.id && !s->player.process && !s->broken);
    if (!needed || goal.action!=WD_RUN || s->retry_at>now) {
        if (s->pending && goal.action!=WD_RUN) s->retry_at=0;
        wd_child_close(&s->stage,false);
        if (s->pending) s->decision.reason=goal.reason;
        return;
    }
    if (!s->stage.process) {
        s->retry_at=0;
        hr=launch(i,s,s->pending ? s->wanted : s->saved);
        if (FAILED(hr)) failure(s,hr,s->pending);
        else s->decision.reason=WD_STARTING;
        return;
    }
    if (failed(&s->stage,&hr)) { failure(s,hr,s->pending); return; }
    if (now-s->stage.started>WD_READY_MS) { failure(s,WD_E_TIMEOUT,s->pending); return; }
    if (s->stage.shared->state==WD_PREPARED) wd_child_control(&s->stage,WD_SHOW,fps);
    if (s->stage.shared->state!=WD_PLAYING) {
        s->decision.reason=WD_STARTING;
        return;
    }
    if (s->pending) {
        Show *next=s->queued;
        if (next) {
            WdListInfo *info=&next->list.info;
            int pos=wd_current(&next->sequence);
            WdPlayback play={info->id,info->revision,pos,next->sequence.seed};
            hr=wd_list_play(app.db,app.displays[i].key,s->wanted,play);
        } else hr=wd_store_assign(app.db,app.displays[i].key,s->wanted);
        if (FAILED(hr)) { failure(s,hr,true); return; }
        free(s->active);
        s->active=next;
        s->queued=nullptr;
        s->saved=s->wanted;
        s->kind=s->next_kind;
        s->pending=false;
        s->failures=0;
    }
    wd_child_close(&s->player,false);
    s->player=s->stage;
    if (s->kind==WD_VIDEO) wd_child_volume(&s->player,volume_for(i));
    s->stage=(WdChild){};
    if (s->active && s->active->preserve) s->active->preserve=false;
    else if (s->active && !s->active->timer.left && !s->active->timer.running) {
        Show *show=s->active;
        const WdStep *step=&show->list.steps[wd_current(&show->sequence)];
        uint64_t media=(uint64_t)s->player.shared->source.duration/WD_MS_100NS;
        wd_timer_set(&show->timer,wd_step_ms(step->seconds,s->kind==WD_VIDEO,media));
    }
    s->decision=goal;
    s->broken=false;
    s->error=S_OK;
}

static void refresh(void)
{
    if (app.rescan && !app.headless)
        wd_visibility(app.displays,app.count,app.covered,&app.fullscreen);
    app.rescan=false;
    uint64_t now=GetTickCount64();
    for (int i=0;i<app.count;i++) {
        playlist_tick(i,now);
        reconcile(i,now);
        if (!app.slots[i].pending) playlist_tick(i,now);
    }
    app.refresh=false;
    notify();
}

static HRESULT assign(int i,WdAssignment a)
{
    if (!app.displays[i].key[0]) return WD_E_DISPLAY;
    Slot *s=&app.slots[i];
    if (!a.id) {
        HRESULT hr=wd_store_assign(app.db,app.displays[i].key,(WdAssignment){});
        if (SUCCEEDED(hr)) reset_slot(s);
        return hr;
    }
    WdSource *source=calloc(1,sizeof(*source));
    if (!source) return E_OUTOFMEMORY;
    HRESULT hr=wd_store_get(app.db,a.id,source);
    if (SUCCEEDED(hr)) {
        clear_stage(s);
        s->next_kind=source->kind;
        s->wanted=a;
        s->pending=true;
        s->error=S_OK;
        s->retry_at=0;
        app.rescan=true;
    }
    free(source);
    return hr;
}

static unsigned local_ms(void)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    return ((t.wHour*60u+t.wMinute)*60+t.wSecond)*1000+t.wMilliseconds;
}

static HRESULT queue_step(int i,Show *show)
{
    int pos=wd_current(&show->sequence);
    if (pos<0) { free(show); return WD_E_LIST; }
    const WdStep *step=&show->list.steps[pos];
    HRESULT hr=assign(i,(WdAssignment){.id=step->asset,.fit=step->fit});
    if (FAILED(hr)) { free(show); return hr; }
    app.slots[i].queued=show;
    return S_OK;
}

static HRESULT begin_list(int i,WdPlayback playing)
{
    Show *show=calloc(1,sizeof(*show));
    if (!show) return E_OUTOFMEMORY;
    HRESULT hr=wd_list_load(app.db,playing.id,&show->list);
    WdListInfo *info=&show->list.info;
    if (FAILED(hr) || !info->count) { free(show); return FAILED(hr) ? hr : WD_E_LIST; }
    int start=-1;
    show->direction=1;
    if (info->mode==WD_DAILY) {
        unsigned wait;
        start=show->daily=wd_schedule(show->list.steps,info->count,local_ms(),&wait);
    } else if (playing.revision==info->revision) start=playing.position;
    else if (playing.revision) {
        int64_t asset=app.slots[i].saved.id;
        for (unsigned j=0;j<info->count;j++) if (show->list.steps[j].asset==asset) {
            start=(int)j;
            break;
        }
    }
    uint32_t seed=playing.revision ? playing.seed : (uint32_t)wd_clock();
    if (!wd_sequence(&show->sequence,info->count,info->mode,seed,start)) {
        free(show);
        return WD_E_LIST;
    }
    return queue_step(i,show);
}

static HRESULT move_list(int i,int direction)
{
    Slot *s=&app.slots[i];
    Show *show=malloc(sizeof(*show));
    if (!show) return E_OUTOFMEMORY;
    *show=*s->active;
    show->tried=0;
    if (direction) {
        if (!wd_advance(&show->sequence,direction)) { free(show); return WD_E_REJECT; }
        show->direction=direction;
        show->ended=false;
        show->timer=(WdTimer){};
    } else {
        wd_timer_due(&show->timer,GetTickCount64(),false);
        show->preserve=true;
    }
    return queue_step(i,show);
}

// The old assignment remains visible while we skip bad files. Bound the total
// number of attempts even if a playlist consists entirely of unavailable media.
static void reject_step(Slot *s,HRESULT hr)
{
    Show *show=s->queued;
    s->queued=nullptr;
    clear_stage(s);
    s->error=hr;
    if (!show->preserve && hr!=WD_E_STALE && hr!=WD_E_STORE && hr!=E_OUTOFMEMORY &&
        ++show->tried<show->list.info.count && wd_advance(&show->sequence,show->direction)) {
        int i=(int)(s-app.slots);
        HRESULT next=queue_step(i,show);
        if (SUCCEEDED(next)) {
            s->retry_at=GetTickCount64()+50;
            return;
        }
        s->error=next;
    } else free(show);
    if (s->active && !wd_timer_left(&s->active->timer,GetTickCount64()))
        s->active->ended=true;
}

static void playlist_tick(int i,uint64_t now)
{
    Slot *s=&app.slots[i];
    Show *show=s->active;
    if (!show || show->ended) return;
    if (show->list.info.count==1) {
        wd_timer_set(&show->timer,0);
        show->ended=true;
        return;
    }
    bool running=!s->pending && s->player.process && s->player.shared->state==WD_PLAYING &&
                 decide(i,WD_VIDEO,true,now,0).action==WD_RUN;
    if (!running) {
        wd_timer_due(&show->timer,now,false);
        return;
    }
    HRESULT hr=S_OK;
    if (show->list.info.mode==WD_DAILY) {
        unsigned wait;
        int target=wd_schedule(show->list.steps,show->list.info.count,local_ms(),&wait);
        if (target<0) { show->ended=true; s->error=WD_E_LIST; return; }
        show->timer=(WdTimer){.running=true,.deadline=now+wait};
        if (show->daily!=target) {
            show->daily=target;
            hr=begin_list(i,(WdPlayback){.id=show->list.info.id});
        }
    } else if (wd_timer_due(&show->timer,now,true)) {
        if (show->sequence.mode==WD_ONCE && show->sequence.cursor+1==show->sequence.count) {
            show->ended=true;
            wd_timer_set(&show->timer,0);
            return;
        }
        hr=move_list(i,1);
    }
    if (FAILED(hr)) {
        s->error=hr;
        show->ended=true;
    }
}

static void status(WdStatus *r,HRESULT result)
{
    *r=(WdStatus){.result=result,.manual=app.manual,.prefs=app.prefs,.pid=GetCurrentProcessId(),
        .topology=app.topology,.count=app.count,.total=app.total,.safe=app.safe,
        .battery=app.battery,.locked=inactive()};
    for (int i=0;i<app.count;i++) {
        Slot *s=&app.slots[i];
        WdChild *c=&s->player;
        WdScreen *a=&r->screen[i];
        *a=(WdScreen){.bounds=app.displays[i].bounds,.asset=s->saved,
            .pending=s->pending ? s->wanted.id : 0,.reason=s->decision.reason,.error=s->error,
            .covered=app.covered[i],.primary=app.displays[i].primary,.available=app.displays[i].key[0]!=0};
        if (s->active) {
            a->playlist=s->active->list.info.id;
            a->position=1u+(unsigned)wd_current(&s->active->sequence);
            a->steps=s->active->list.info.count;
            a->remaining=wd_timer_left(&s->active->timer,GetTickCount64());
            a->ended=s->active->ended;
        }
        if (s->queued) a->queued_list=s->queued->list.info.id;
        if (!a->available) a->reason=WD_OFFLINE;
        else if (!c->process && FAILED(s->error) && !s->pending &&
                 s->decision.action==WD_RUN) a->reason=WD_FAILURE;
        if (c->process) {
            a->pid=GetProcessId(c->process);
            a->vendor=c->shared->vendor;
            a->device=c->shared->device;
            a->sound=(WdSound)c->shared->sound;
            a->sound_error=(HRESULT)c->shared->sound_error;
            a->audio_frames=(uint64_t)InterlockedCompareExchange64(&c->shared->audio_frames,0,0);
            a->frames=InterlockedCompareExchange64(&c->shared->frames,0,0);
            a->requests=InterlockedCompareExchange64(&c->shared->requests,0,0);
            a->first_us=InterlockedCompareExchange64(&c->shared->first_us,0,0);
        }
        wd_copy(a->label,WD_LEN(a->label),app.displays[i].label);
    }
}

static HRESULT execute(const WdCommand *c)
{
    int i=c->index;
    if (c->op==WD_SET || c->op==WD_CLEAR || c->op==WD_NEXT || c->op==WD_CANCEL ||
        c->op==WD_PLAY_LIST || c->op==WD_STOP_LIST || c->op==WD_PREVIOUS) {
        if (i>=app.count || (c->topology && c->topology!=app.topology)) return WD_E_DISPLAY;
    }
    switch (c->op) {
    case WD_STATUS: return S_OK;
    case WD_OPEN: return library();
    case WD_SET: return assign(i,c->asset);
    case WD_CLEAR: return assign(i,(WdAssignment){});
    case WD_CANCEL:
        clear_stage(&app.slots[i]);
        app.slots[i].error=S_OK;
        return S_OK;
    case WD_GLOBAL:
        app.manual=c->manual;
        for (int j=0;j<app.count;j++) if (!app.slots[j].broken) app.slots[j].error=S_OK;
        if (c->manual==WD_AUTO) {
            app.safe=false;
            app.rescan=true;
            for (int j=0;j<app.count;j++) {
                Slot *s=&app.slots[j];
                s->broken=false;
                s->retry_at=0;
                s->failures=0;
                s->error=S_OK;
            }
        }
        tray(NIM_MODIFY);
        return S_OK;
    case WD_PREFS: {
        bool change=c->prefs.autostart!=app.prefs.autostart;
        if (change && !wd_autostart(c->prefs.autostart)) return WD_E_STORE;
        HRESULT hr=wd_store_settings(app.db,c->prefs);
        if (SUCCEEDED(hr)) {
            bool migrate=c->prefs.gpu!=app.prefs.gpu;
            if (app.prefs.sound && (!c->prefs.sound || app.prefs.speaker!=c->prefs.speaker) &&
                app.prefs.speaker<(unsigned)app.count)
                wd_child_volume(&app.slots[app.prefs.speaker].player,0);
            app.prefs=c->prefs;
            if (migrate) for (int j=0;j<app.count;j++) {
                Slot *slot=&app.slots[j];
                if (slot->pending && slot->next_kind==WD_VIDEO) wd_child_close(&slot->stage,false);
                if (!slot->pending && slot->saved.id && slot->kind==WD_VIDEO)
                    (slot->active ? move_list(j,0) : assign(j,slot->saved));
            }
        } else if (change) wd_autostart(app.prefs.autostart);
        app.rescan=true;
        return hr;
    }
    case WD_PLAY_LIST: return begin_list(i,(WdPlayback){.id=c->asset.id});
    case WD_STOP_LIST: {
        Slot *s=&app.slots[i];
        if (!s->active && !s->queued) return WD_E_REJECT;
        HRESULT hr=wd_store_assign(app.db,app.displays[i].key,s->saved);
        if (SUCCEEDED(hr)) {
            clear_stage(s);
            free(s->active);
            s->active=nullptr;
            s->error=S_OK;
        }
        return hr;
    }
    case WD_PREVIOUS:
    case WD_NEXT: {
        if (app.slots[i].active) return move_list(i,c->op==WD_NEXT ? 1 : -1);
        if (c->op==WD_PREVIOUS) return WD_E_REJECT;
        WdAssignment a=app.slots[i].saved;
        a.id=wd_store_next(app.db,a.id,false);
        return a.id ? assign(i,a) : WD_E_MOVED;
    }
    case WD_LIST_CHANGED:
    case WD_REFRESH: {
        HWND w=library_window();
        if (w && c->op==WD_REFRESH) PostMessageW(w,WD_NOTIFY,2,0);
        for (int j=0;j<app.count;j++) {
            Slot *s=&app.slots[j];
            if (c->asset.id && s->saved.id==c->asset.id) restore(j);
            else if (s->queued || (s->active && !s->pending)) {
                Show *show=s->queued ? s->queued : s->active;
                WdListInfo *info=&show->list.info;
                WdPlayback p={info->id,info->revision,wd_current(&show->sequence),show->sequence.seed};
                WdPlaylist check;
                HRESULT hr=wd_list_load(app.db,p.id,&check);
                if (FAILED(hr)) { clear_stage(s); s->error=hr; }
                else if (check.info.revision!=p.revision) {
                    hr=begin_list(j,p);
                    if (FAILED(hr)) s->error=hr;
                }
            }
        }
        app.rescan=true;
        return S_OK;
    }
    case WD_SAFE:
        app.safe=true;
        tray(NIM_MODIFY);
        return library();
    case WD_CLEAR_ALL:
        for (int j=0;j<app.count;j++) {
            HRESULT hr=assign(j,(WdAssignment){});
            if (FAILED(hr)) return hr;
        }
        return S_OK;
    case WD_QUIT:
        SetTimer(app.window,TIMER_CLOSE,80,nullptr);
        return S_OK;
    }
    return E_INVALIDARG;
}

static void handle(const WdCommand *c,WdStatus *r)
{
    HRESULT hr=execute(c);
    if (c->op!=WD_STATUS && c->op!=WD_OPEN && c->op!=WD_QUIT) refresh();
    if (r) status(r,hr);
}

static void context_menu(void)
{
    HMENU menu=CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu,MF_STRING,MENU_OPEN,L"Открыть библиотеку");
    AppendMenuW(menu,MF_STRING,MENU_NEXT,L"Следующие обои");
    AppendMenuW(menu,MF_STRING,MENU_SOUND,app.prefs.sound ? L"Выключить звук" : L"Включить звук");
    SetMenuDefaultItem(menu,MENU_OPEN,FALSE);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    for (int i=0;i<app.count;i++) {
        WCHAR line[96];
        Slot *s=&app.slots[i];
        swprintf(line,WD_LEN(line),L"Экран %d  ·  %ls",i+1,wd_reason(FAILED(s->error) ? WD_FAILURE : s->decision.reason));
        AppendMenuW(menu,MF_STRING|MF_GRAYED,0,line);
    }
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,MENU_AUTO,L"Автоматически");
    AppendMenuW(menu,MF_STRING,MENU_HOLD,L"Пауза");
    AppendMenuW(menu,MF_STRING,MENU_UNLOAD,L"Выгрузить из памяти");
    CheckMenuRadioItem(menu,MENU_HOLD,MENU_UNLOAD,app.manual==WD_PAUSE ? MENU_HOLD :
                       app.manual==WD_UNLOAD ? MENU_UNLOAD : MENU_AUTO,MF_BYCOMMAND);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,MENU_EXIT,L"Выйти из WallpaperDesk");
    POINT point;
    GetCursorPos(&point);
    SetForegroundWindow(app.window);
    UINT id=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,point.x,point.y,app.window,nullptr);
    DestroyMenu(menu);
    PostMessageW(app.window,WM_NULL,0,0);
    if (id==MENU_OPEN) library();
    if (id==MENU_EXIT) app.ending=true;
    if (id==MENU_NEXT) handle(&(WdCommand){.op=WD_NEXT},nullptr);
    if (id==MENU_SOUND) {
        WdSettings prefs=app.prefs;
        prefs.sound=!prefs.sound;
        handle(&(WdCommand){.op=WD_PREFS,.prefs=prefs},nullptr);
    }
    if (id==MENU_AUTO || id==MENU_HOLD || id==MENU_UNLOAD)
        handle(&(WdCommand){.op=WD_GLOBAL,.manual=id==MENU_HOLD ? WD_PAUSE :
                                id==MENU_UNLOAD ? WD_UNLOAD : WD_AUTO},nullptr);
}

static void CALLBACK window_event(HWINEVENTHOOK hook,DWORD event,HWND w,LONG obj,LONG child,DWORD tid,DWORD tick)
{
    (void)hook; (void)tid; (void)tick;
    if (!w || app.hook_pending || inactive() || app.manual==WD_UNLOAD ||
        (event>=EVENT_OBJECT_CREATE && (obj!=OBJID_WINDOW || child!=CHILDID_SELF)) ||
        (GetWindowLongPtrW(w,GWL_STYLE)&WS_CHILD)) return;
    if (!app.prefs.pause_covered && app.prefs.preset!=WD_GAME) return;
    bool active=false;
    for (int i=0;i<app.count;i++) {
        Slot *s=&app.slots[i];
        if ((s->saved.id && (s->active || s->kind==WD_VIDEO || app.prefs.preset==WD_GAME)) || s->pending) active=true;
    }
    if (!active) return;
    app.hook_pending=true;
    SetTimer(app.window,TIMER_WINDOWS,event==EVENT_SYSTEM_FOREGROUND ? 15 : 45,nullptr);
}

static void listen(void)
{
    if (app.headless) return;
    WTSRegisterSessionNotification(app.window,NOTIFY_FOR_THIS_SESSION);
    app.power[0]=RegisterPowerSettingNotification(app.window,&GUID_SESSION_DISPLAY_STATUS,DEVICE_NOTIFY_WINDOW_HANDLE);
    app.power[1]=RegisterPowerSettingNotification(app.window,&GUID_ACDC_POWER_SOURCE,DEVICE_NOTIFY_WINDOW_HANDLE);
    app.power[2]=RegisterPowerSettingNotification(app.window,&savings,DEVICE_NOTIFY_WINDOW_HANDLE);
    const DWORD events[][2]={
        {EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND},
        {EVENT_SYSTEM_MINIMIZESTART,EVENT_SYSTEM_MINIMIZEEND},
        {EVENT_OBJECT_SHOW,EVENT_OBJECT_HIDE},
        {EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE},
        {EVENT_OBJECT_CLOAKED,EVENT_OBJECT_UNCLOAKED},
        {EVENT_SYSTEM_DESKTOPSWITCH,EVENT_SYSTEM_DESKTOPSWITCH}
    };
    for (size_t i=0;i<WD_LEN(events);i++) app.hooks[i]=SetWinEventHook(events[i][0],events[i][1],
        nullptr,window_event,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
}

static void unlisten(void)
{
    if (app.headless) return;
    WTSUnRegisterSessionNotification(app.window);
    for (size_t i=0;i<WD_LEN(app.power);i++) if (app.power[i]) UnregisterPowerSettingNotification(app.power[i]);
    for (size_t i=0;i<WD_LEN(app.hooks);i++) if (app.hooks[i]) UnhookWinEvent(app.hooks[i]);
}

static LRESULT CALLBACK controller_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==app.taskbar && msg!=0) {
        tray(NIM_ADD);
        SetTimer(window,TIMER_EXPLORER,350,nullptr);
        return 0;
    }
    switch (msg) {
    case WM_TIMER:
        KillTimer(window,wp);
        if (wp==TIMER_CLOSE) app.ending=true;
        if (wp==TIMER_WINDOWS) {
            app.hook_pending=false;
            app.refresh=app.rescan=true;
        }
        if (wp==TIMER_DISPLAY || wp==TIMER_EXPLORER) {
            topology(wp==TIMER_EXPLORER);
            app.refresh=true;
        }
        return 0;
    case TRAY_MESSAGE:
        if (LOWORD(lp)==WM_CONTEXTMENU) context_menu();
        if (LOWORD(lp)==NIN_SELECT || LOWORD(lp)==NIN_KEYSELECT) library();
        return 0;
    case WM_POWERBROADCAST:
        if (wp==PBT_APMSUSPEND) app.sleeping=true;
        if (wp==PBT_APMRESUMEAUTOMATIC || wp==PBT_APMRESUMESUSPEND) app.sleeping=false;
        if (wp==PBT_POWERSETTINGCHANGE && lp) {
            POWERBROADCAST_SETTING *s=(POWERBROADCAST_SETTING *)lp;
            if (IsEqualGUID(&s->PowerSetting,&GUID_SESSION_DISPLAY_STATUS) && s->DataLength>=1)
                app.display_off=s->Data[0]==0;
        }
        power();
        app.refresh=app.rescan=true;
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        if (wp==WTS_SESSION_LOCK) app.locked=true;
        if (wp==WTS_SESSION_UNLOCK) app.locked=false;
        if (wp==WTS_CONSOLE_DISCONNECT || wp==WTS_REMOTE_DISCONNECT) app.disconnected=true;
        if (wp==WTS_CONSOLE_CONNECT || wp==WTS_REMOTE_CONNECT) app.disconnected=false;
        app.refresh=app.rescan=true;
        return 0;
    case WM_TIMECHANGE:
        app.refresh=true;
        return 0;
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
    case WM_SETTINGCHANGE:
        SetTimer(window,TIMER_DISPLAY,180,nullptr);
        return 0;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wp) app.ending=true;
        return 0;
    case WM_CLOSE: app.ending=true; return 0;
    }
    return DefWindowProcW(window,msg,wp,lp);
}

static void sooner(uint64_t *deadline,uint64_t other)
{
    if (other && (!*deadline || *deadline>other)) *deadline=other;
}

static void loop(void)
{
    while (!app.ending) {
        if (app.refresh) refresh();
        HANDLE events[2+4*WD_MAX_OUTPUTS]={wd_server_event(app.server)};
        DWORD n=1;
        if (app.library) events[n++]=app.library;
        uint64_t deadline=wd_server_timeout(app.server);
        for (int i=0;i<app.count;i++) {
            Slot *s=&app.slots[i];
            if (s->player.process) {
                events[n++]=s->player.process;
                events[n++]=s->player.status;
                if (s->decision.action==WD_HOLD) sooner(&deadline,s->decision.deadline);
            }
            if (s->stage.process) {
                events[n++]=s->stage.process;
                events[n++]=s->stage.status;
                sooner(&deadline,s->stage.started+WD_READY_MS+1);
            }
            if (s->active && s->active->timer.running && !s->pending && !s->active->ended)
                sooner(&deadline,s->active->timer.deadline);
            if (s->retry_at && (s->pending || (s->decision.action==WD_RUN && !s->broken)))
                sooner(&deadline,s->retry_at);
        }
        uint64_t now=GetTickCount64();
        DWORD timeout=deadline ? (deadline>now ? (DWORD)(deadline-now) : 0u) : INFINITE;
        DWORD result=MsgWaitForMultipleObjectsEx(n,events,timeout,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_FAILED) break;
        if (result==WAIT_OBJECT_0+n) {
            MSG msg;
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.message==WM_QUIT) app.ending=true;
                DispatchMessageW(&msg);
            }
        } else if (result==WAIT_OBJECT_0) wd_server_pump(app.server);
        else if (result==WAIT_TIMEOUT) {
            if (wd_server_timeout(app.server) && GetTickCount64()>=wd_server_timeout(app.server))
                wd_server_pump(app.server);
            app.refresh=true;
        } else if (app.library && result==WAIT_OBJECT_0+1) {
            CloseHandle(app.library);
            app.library=nullptr;
        } else app.refresh=true;
    }
}

static int start(HINSTANCE instance,bool silent,bool safe)
{
    app.headless=GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)!=0;
    app.safe=safe;
    app.taskbar=RegisterWindowMessageW(L"TaskbarCreated");
    app.icon=LoadIconW(instance,MAKEINTRESOURCEW(SHELL_ICON));
    if (!app.icon) app.icon=LoadIconW(nullptr,IDI_APPLICATION);
    WNDCLASSEXW wc={.cbSize=sizeof(wc),.lpfnWndProc=controller_proc,.hInstance=instance,
                     .hIcon=app.icon,.lpszClassName=WD_CONTROLLER};
    if (!RegisterClassExW(&wc)) return 3;
    app.window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,WD_CONTROLLER,WD_ID,WS_POPUP,
                               0,0,0,0,nullptr,nullptr,instance,nullptr);
    if (!app.window || !(app.job=wd_job()) || !(app.db=wd_store_open()) || !(app.server=wd_server_open(handle))) {
        if (!silent && !app.headless)
            MessageBoxW(nullptr,L"Не удалось открыть библиотеку или канал управления.",WD_ID,MB_ICONERROR);
        return 4;
    }
    app.prefs=wd_store_prefs(app.db);
    if (!app.headless) power();
    topology(true);
    listen();
    tray(NIM_ADD);
    refresh();
    if (!silent && FAILED(library()) && !app.headless)
        MessageBoxW(nullptr,L"Не найдено окно библиотеки. Распакуйте все файлы приложения вместе.",
                    WD_ID,MB_ICONERROR);
    loop();
    unlisten();
    tray(NIM_DELETE);
    wd_server_close(app.server);
    HWND ui=library_window();
    if (ui) PostMessageW(ui,WM_CLOSE,0,0);
    for (int i=0;i<app.count;i++) reset_slot(&app.slots[i]);
    wd_store_close(app.db);
    if (app.library) {
        WaitForSingleObject(app.library,550);
        CloseHandle(app.library);
    }
    CloseHandle(app.job);
    DestroyWindow(app.window);
    return 0;
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE prior,PWSTR cmd,int show)
{
    (void)prior; (void)cmd; (void)show;
    wd_initialize();
    int argc;
    WCHAR **args=CommandLineToArgvW(GetCommandLineW(),&argc);
    bool silent=args && argc==2 && !wcscmp(args[1],L"--tray");
    bool safe=args && argc==2 && !wcscmp(args[1],L"--safe");
    if (args) LocalFree(args);
    WCHAR name[180];
    if (!wd_instance(name,WD_LEN(name),L"Local\\",L"instance")) return 1;
    HANDLE mutex=CreateMutexW(nullptr,FALSE,name);
    if (!mutex) return 1;
    if (GetLastError()==ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        if (silent) return 0;
        for (int i=0;i<35;i++) {
            WdStatus state={};
            if (SUCCEEDED(wd_call((WdCommand){.op=WD_STATUS},&state))) {
                AllowSetForegroundWindow(state.pid);
                return FAILED(wd_call((WdCommand){.op=safe ? WD_SAFE : WD_OPEN},nullptr));
            }
            Sleep(30);
        }
        return 2;
    }
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    int result=start(instance,silent,safe);
    if (SUCCEEDED(hr)) CoUninitialize();
    CloseHandle(mutex);
    return result;
}
