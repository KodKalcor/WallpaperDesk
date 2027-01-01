#include "control.h"
#include "events.h"
#include <shellapi.h>
#include <wtsapi32.h>
#include <stdio.h>
#include <stdlib.h>

enum { TRAY_MESSAGE=WM_APP+1, REFRESH=WM_APP+2, TIMER_WINDOWS=2,
       TIMER_CLOSE=3, TIMER_DISPLAY=4, TIMER_EXPLORER=5, TIMER_CLEAN=6, SHELL_ICON=101,
       MENU_OPEN=1, MENU_NEXT, MENU_HOLD, MENU_AUTO, MENU_UNLOAD, MENU_EXIT, MENU_SOUND, MENU_UPDATES, MENU_ABOUT };

Controller app;
static uint64_t completed_token;
static uint64_t last_window_scan;
static bool completed_ok;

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

static void reveal_library(void)
{
    AllowSetForegroundWindow(GetProcessId(app.library));
    HWND w=library_window();
    if (w) PostMessageW(w,WD_NOTIFY,app.library_page,0);
}

static DWORD WINAPI launch_library(void *args)
{
    // CreateProcess can block during a cold launch. Only the worker touches
    // library_result until it exits. The controller keeps its job alive.
    wd_spawn(L"DeskLibrary.exe",args,app.job,nullptr,0,&app.library_result);
    return 0;
}

static void collect_library(bool closing)
{
    if (!app.library_start) return;
    WaitForSingleObject(app.library_start,INFINITE);
    CloseHandle(app.library_start);
    app.library_start=nullptr;
    app.library=app.library_result;
    app.library_result=nullptr;
    if (closing) return;
    if (app.library) reveal_library();
    else if (!app.headless) {
        NOTIFYICONDATAW notice={.cbSize=sizeof(notice),.hWnd=app.window,.uID=ID_TRAY,
                                 .uFlags=NIF_INFO,.dwInfoFlags=NIIF_ERROR};
        wd_copy(notice.szInfoTitle,WD_LEN(notice.szInfoTitle),WD_ID);
        wd_copy(notice.szInfo,WD_LEN(notice.szInfo),
                L"Не удалось открыть библиотеку. Проверьте, что все файлы приложения распакованы вместе.");
        Shell_NotifyIconW(NIM_MODIFY,&notice);
    }
}

static HRESULT library_page(WPARAM page)
{
    app.library_page=page;
    if (app.library_start) return S_OK;
    if (app.library && WaitForSingleObject(app.library,0)==WAIT_OBJECT_0) {
        CloseHandle(app.library);
        app.library=nullptr;
    }
    if (app.library) {
        reveal_library();
        return S_OK;
    }
    WCHAR path[WD_PATH];
    if (!wd_sibling(path,L"DeskLibrary.exe") || GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES)
        return WD_E_CRASH;
    WCHAR *arg=page==3 ? L"--updates" : page==4 ? L"--about" : L"--library";
    app.library_start=CreateThread(nullptr,0,launch_library,arg,0,nullptr);
    return app.library_start ? S_OK : WD_E_CRASH;
}

static HRESULT library(void)
{
    return library_page(1);
}

static void reset_blend(Slot *s)
{
    if (!s->transition) return;
    if (s->active && s->early) s->active->timer=s->blend.end;
    wd_child_envelope(&s->player,0);
    if (s->blend.started) wd_child_envelope(&s->stage,0);
    s->blend=(WdBlend){};
    s->transition=s->early=false;
    s->blend_wake=0;
}

void wd_clear_stage(Slot *s)
{
    if (s->catching_up) s->hidden=(WdHidden){};
    wd_child_close(&s->stage,false);
    wd_child_close(&s->companion,false);
    reset_blend(s);
    free(s->queued);
    s->queued=nullptr;
    s->pending=false;
    s->catching_up=false;
    s->seek_ms=0;
    s->wanted=(WdAssignment){};
}

void wd_reset_slot(Slot *s)
{
    wd_clear_stage(s);
    wd_child_close(&s->player,false);
    free(s->active);
    *s=(Slot){};
}

static HRESULT begin_list(int i,WdPlayback playing);
static HRESULT queue_step(int i,Show *show);
static HRESULT move_list(int i,int direction);
static void playlist_tick(int i,uint64_t now);
static void follow_time(int i,uint64_t now);
static void reject_step(Slot *s,HRESULT hr);

static void plan_blend(Slot *s,uint64_t now,bool early)
{
    if (!app.prefs.fade_ms || !s->pending || !s->player.process || !s->active || !s->queued) return;
    if (!early && (s->wanted.id==s->saved.id || s->player.shared->state!=WD_PLAYING)) return;
    unsigned request=app.prefs.fade_ms;
    if (!early && request>WD_FADE_MANUAL) request=WD_FADE_MANUAL;
    uint64_t left=early ? wd_timer_left(&s->active->timer,now) : 0;
    wd_blend_plan(&s->blend,request,early ? s->active->duration : WD_DAY,left,now);
    if (s->queued->list.info.trigger==WD_TIMED && s->queued->list.info.mode!=WD_DAILY) {
        unsigned seconds=s->queued->list.steps[wd_current(&s->queued->sequence)].seconds;
        wd_blend_limit(&s->blend,wd_step_ms(seconds,s->next_kind==WD_VIDEO,s->next_media_ms));
    }
    if (!s->blend.span) return;
    // A cold recovery may have passed the original deadline while opening
    // the outgoing host. Preserve that timeline for the incoming one.
    if (early && s->active->restore_intro && s->active->timer.running)
        s->blend.end=s->active->timer;
    wd_timer_due(&s->active->timer,now,false);
    s->transition=true;
    s->early=early;
}

static unsigned reserve_for(const Slot *s,WdKind kind)
{
    return kind==WD_VIDEO && s->video_reserve>WD_PREROLL_MS ? s->video_reserve : WD_PREROLL_MS;
}

static unsigned preroll(const Slot *s)
{
    const Show *show=s->active;
    if (show->list.info.trigger!=WD_TIMED || show->ended ||
        (show->sequence.mode==WD_ONCE && show->sequence.cursor+1==show->sequence.count)) return 0;
    unsigned lead=wd_fade_lead(app.prefs.fade_ms,show->duration);
    return lead ? lead-WD_PREROLL_MS+reserve_for(s,WD_VIDEO) : 0;
}

static void sync_blend(Slot *s)
{
    WdBlend *mix=&s->blend;
    wd_child_envelope(&s->player,wd_envelope(s->blend_at,mix->span,false,!mix->end.running));
    wd_child_envelope(&s->stage,wd_envelope(s->blend_at,mix->span,true,!mix->end.running));
}

static void blend_activity(Slot *s,uint64_t now,bool running)
{
    WdBlend *mix=&s->blend;
    if (mix->end.running==running) return;
    wd_timer_due(&mix->end,now,running);
    if (mix->started) {
        // On pause convert the shared origin to elapsed time. The same
        // subtraction on resume converts it back without counting the pause.
        s->blend_at=wd_clock()-s->blend_at;
        sync_blend(s);
    }
}

static void failure(Slot *s,HRESULT hr,bool changing)
{
    if (changing && s->queued) {
        reject_step(s,hr);
        return;
    }
    wd_clear_stage(s);
    s->error=FAILED(hr) ? hr : WD_E_CRASH;
    if (changing) return; // A rejected replacement cannot invalidate the previous assignment.
    wd_child_close(&s->player,false);
    if (++s->failures>=3 || hr==WD_E_MOVED || hr==WD_E_VIDEO || hr==WD_E_DECODER ||
        hr==WD_E_FORMAT || hr==WD_E_TOO_BIG) s->broken=true;
    else s->retry_at=wd_clock_ms()+WD_RETRY_MS;
}

static void restore(int index)
{
    Slot *s=&app.slots[index];
    wd_reset_slot(s);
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
        wd_layout_cancel(S_OK);
        app.temporary=0;
        app.profile_failed=app.restore_base=false;
        for (int i=0;i<app.count;i++) wd_reset_slot(&app.slots[i]);
        app.total=total;
        app.count=count;
        app.topology++;
        memcpy(app.displays,fresh,sizeof(fresh));
        WdBinding rows[WD_MAX_OUTPUTS]={};
        unsigned mask=0;
        HRESULT hr=count ? wd_layout_read(app.db,app.displays,count,0,rows,&mask) : S_OK;
        wd_links(app.links,rows,count);
        for (int i=0;i<count;i++) if (owner(i)) {
            if (FAILED(hr)) app.slots[i].error=hr;
            else restore(i);
        }
    }
    app.rescan=true;
}

bool wd_failed(WdChild *c,HRESULT *hr)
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

// At most two hosts are alive for a playlist. Only they animate each frame.
// The controller wakes for preparation, the first visible frame and the end.
static bool blend_ready(Slot *s,Route route,uint64_t now,int fps)
{
    WdChannel *ch=s->stage.shared;
    WdBlend *mix=&s->blend;
    if (s->next_kind==WD_VIDEO) wd_child_volume(&s->stage,wd_group_volume(route.run));
    if (!mix->started) {
        if (ch->state!=WD_PREPARED) return false;
        const Show *show=s->queued;
        unsigned intro=s->early ? s->active->restore_intro : 0;
        if (show->list.info.trigger==WD_TIMED && show->list.info.mode!=WD_DAILY) {
            unsigned seconds=show->list.steps[wd_current(&show->sequence)].seconds;
            wd_blend_limit(mix,wd_step_ms(seconds,s->next_kind==WD_VIDEO,ch->source.duration/WD_MS_100NS));
            if (s->early && !intro) {
                unsigned lag=wd_blend_lag(mix,now,s->stage.prepared);
                int64_t duration=ch->source.duration/WD_MS_100NS;
                if (lag && (s->next_kind==WD_PHOTO || (duration>0 &&
                    wd_child_seek(&s->stage,lag%(uint64_t)duration,(int64_t)now))))
                    intro=lag;
                else wd_blend_allow_late(mix,now,s->kind==WD_PHOTO);
            }
        }
        if (intro && mix->end.running && wd_timer_left(&mix->end,now)<=mix->span) {
            // Both layers use this deadline for catch-up. Include the
            // entire time spent opening them, even if the overlap ended.
            intro=mix->span-(unsigned)wd_timer_left(&mix->end,now);
            if (now>mix->end.deadline) intro+=(unsigned)(now-mix->end.deadline);
            mix->started=true;
        } else if (!wd_blend_start(mix,now)) {
            s->blend_wake=mix->end.deadline-mix->span;
            return false;
        } else intro=mix->span-(unsigned)wd_timer_left(&mix->end,now);
        s->active->restore_intro=0;
        s->blend_at=((int64_t)now-intro)*WD_MS_100NS;
        sync_blend(s);
    }
    wd_child_route(&s->stage,route.run,route.retain,fps);
    if (now<mix->end.deadline) {
        s->blend_wake=mix->end.deadline;
        return false;
    }
    if (ch->state==WD_PLAYING && ch->opacity==255) return true;
    // The last presentation can trail the timer by one compositor frame.
    // Acknowledge it before retiring the bottom layer.
    s->blend_wake=(mix->end.deadline>s->stage.prepared ? mix->end.deadline : s->stage.prepared)+2000;
    if (now>=s->blend_wake) failure(s,WD_E_TIMEOUT,true);
    return false;
}

// After both hosts were released, the timeline can land inside a blend.
// Prepare both files concurrently. The companion stays invisible and silent
// until it is adopted into the regular two-layer transition. The first
// host's status event is sufficient to drive that handoff.
static void prepare_companion(int i,Slot *s,unsigned run)
{
    const Show *show=s->queued;
    if (!s->catching_up || !show || !show->restore_intro || s->player.process ||
        s->companion.process || (unsigned)show->restore_next>=show->list.info.count) return;
    const WdStep *step=&show->list.steps[show->restore_next];
    Slot peer={.transition=true,.pending=true,.catching_up=true,
               .seek_ms=show->restore_intro,.hidden=s->hidden};
    WdAssignment a={.id=step->asset,.fit=step->fit};
    if (SUCCEEDED(wd_stage(i,&peer,app.links,a,run))) s->companion=peer.stage;
}

static bool same_layer(const WdChild *child,WdAssignment a)
{
    const WdChannel *ch=child->shared;
    return ch && a.id==ch->source.id && a.fit==ch->fit && a.matte==ch->matte;
}

static void adopt_companion(Slot *s,WdChild peer)
{
    if (!peer.process) return;
    if (s->pending && !s->stage.process && (s->early || s->catching_up) &&
        same_layer(&peer,s->wanted))
        s->stage=peer;
    else wd_child_close(&peer,false);
}

// The same asset can occur again with a different media clock. Compare
// the launch origin with the newly resolved visit once the reader is ready.
// This also covers a companion that was still loading at adoption.
static bool align_return(WdChild *child,uint64_t since,uint64_t seek_ms,uint64_t now)
{
    WdChannel *ch=child->shared;
    if (ch->source.kind==WD_PHOTO) return true;
    int64_t prior=InterlockedCompareExchange64(&ch->media_origin_ms,0,0);
    int64_t origin=(int64_t)since-(int64_t)seek_ms;
    if (prior==origin) return true;
    int64_t duration=ch->source.duration/WD_MS_100NS;
    if (duration<=0 || now<since) return false;
    if ((prior%duration-origin%duration)%duration==0) return true;
    uint64_t position=wd_media_after(seek_ms,now-since,(uint64_t)duration);
    return wd_child_seek(child,position,(int64_t)now);
}

// A late wake can land inside the same pair on a later pass. Keep the
// two invisible surfaces in their original order. Never repurpose a
// lower surface as an overlay or reuse a host already told to present.
static bool keep_pair(Slot *s,WdChild lower,WdChild upper,uint64_t now)
{
    const Show *show=s->queued;
    if (!lower.process || !s->catching_up || !show || !show->restore_intro ||
        (unsigned)show->restore_next>=show->list.info.count ||
        s->player.process || s->stage.process || s->companion.process) return false;
    const WdStep *step=&show->list.steps[show->restore_next];
    WdAssignment next={.id=step->asset,.fit=step->fit};
    if (!same_layer(&lower,s->wanted) || !same_layer(&upper,next) ||
        !upper.shared->translucent || lower.shared->state!=WD_PREPARED ||
        upper.shared->state!=WD_PREPARED || (lower.shared->control&255)!=WD_STAGE ||
        (upper.shared->control&255)!=WD_STAGE) return false;
    if (!align_return(&upper,s->hidden.since,show->restore_intro,now)) return false;
    // Let reconcile verify the measured duration and align the lower
    // video as usual. The upper one is adopted only after the first frame.
    lower.prepared=0;
    s->stage=lower;
    s->companion=upper;
    return true;
}

static uint64_t stage_deadline(const Slot *s)
{
    // Holding a prepared decoder through a complete cycle must not
    // exhaust the timeout for seeking to the new visit. Preserve the
    // original launch time for startup measurements and loading timeouts.
    uint64_t start=s->stage.started;
    if (s->catching_up && s->stage.prepared && s->hidden.since>start) start=s->hidden.since;
    return start+WD_READY_MS;
}

// On a first visit after upgrading, the hidden interval may already have
// crossed several repetitions of an asset with an inaccurate catalog time.
// Resolve the original cursor against the corrected list before exposing
// any pixels. Reuse the prepared decoder if it is still the target.
static void correct_return(int i,Slot *s,uint64_t now)
{
    WdChild ready=s->stage;
    s->stage=(WdChild){};
    WdHidden hidden=s->hidden;
    wd_clear_stage(s);
    s->hidden=hidden;
    s->hidden.running=true;
    follow_time(i,now);
    if (s->catching_up && wd_child_seek(&ready,s->seek_ms,(int64_t)now))
        adopt_companion(s,ready);
    else wd_child_close(&ready,false);
    s->blend_wake=now;
}

// A playlist can be edited between the user's Play command and the first
// frame. On a revision conflict only, reload that same list once. Reuse
// the already visible player if the new starting item still matches. A
// second conflict, a deleted list or an empty list remains an error.
static HRESULT refresh_launch(int i,Slot *s)
{
    Show *fresh=nullptr;
    HRESULT hr=wd_show_load((WdPlayback){.id=s->queued->list.info.id},0,&fresh);
    if (FAILED(hr)) return hr;
    const WdStep *step=&fresh->list.steps[wd_current(&fresh->sequence)];
    if (step->asset!=s->wanted.id || step->fit!=s->wanted.fit) {
        hr=queue_step(i,fresh);
        if (FAILED(hr)) return hr;
        app.refresh=true;
        return S_FALSE;
    }
    free(s->queued);
    s->queued=fresh;
    return wd_group_write(i,s->wanted,fresh);
}

static void reconcile(int i,uint64_t now)
{
    Slot *s=&app.slots[i];
    int fps=wd_limit(app.prefs);
    s->blend_wake=0;
    Route current=wd_route_for(app.links,i,s->transition ? WD_VIDEO : s->kind,s->saved.id!=0,now,true);
    if (s->transition && current.choice.action==WD_RELEASE) {
        // Recreate an automatic transition from the old clip's saved position.
        // An explicit Next remains queued while the session is unavailable.
        if (s->early) wd_clear_stage(s);
        else reset_blend(s);
        current=wd_route_for(app.links,i,s->kind,s->saved.id!=0,now,true);
    }
    if (s->early && s->active->list.info.mode==WD_DAILY && current.run && !s->blend.end.running) {
        // A daily plan follows civil time after a pause, even across midnight.
        wd_clear_stage(s);
        current=wd_route_for(app.links,i,s->kind,true,now,true);
    }
    if (s->transition) blend_activity(s,now,current.run!=0);
    Route next_route=s->pending && !s->transition ?
        wd_route_for(app.links,i,s->next_kind,true,now,false) : current;
    WdDecision old=current.choice,goal=next_route.choice;
    s->decision=old;
    HRESULT hr;
    if (s->player.process) {
        if (old.action==WD_RELEASE) {
            if (s->kind==WD_VIDEO) {
                WdChannel *ch=s->player.shared;
                s->resume_at=InterlockedCompareExchange64(&ch->position,0,0);
                s->resume_stamp=ch->source.stamp;
            }
            wd_child_close(&s->player,false);
        } else if (wd_failed(&s->player,&hr)) {
            if (s->pending) {
                wd_child_close(&s->player,false);
                reset_blend(s);
            }
            else failure(s,hr,false);
        } else if (s->catching_up) {
            // Keep the last frame still and silent until the replacement
            // decoder presents the frame corresponding to wall time.
            wd_child_volume(&s->player,0);
            wd_child_route(&s->player,0,current.retain,fps);
        } else {
            if (s->kind==WD_VIDEO) wd_child_volume(&s->player,wd_group_volume(current.run));
            wd_child_route(&s->player,current.run,current.retain,fps);
            if (now>s->player.started+60000) s->failures=0;
        }
    }

    if (s->transition && s->stage.process) {
        if (wd_failed(&s->stage,&hr)) { failure(s,hr,true); return; }
        if (s->stage.shared->state==WD_LOADING && now>=s->stage.started+WD_READY_MS) {
            failure(s,WD_E_TIMEOUT,true);
            return;
        }
    }
    if (s->transition && !current.run) {
        s->retry_at=0;
        wd_child_volume(&s->stage,0);
        if (s->blend.started) {
            wd_child_route(&s->stage,0,current.retain,fps);
        }
        return;
    }
    bool needed=s->pending || (s->saved.id && !s->player.process && !s->broken);
    if (!needed || goal.action!=WD_RUN || s->retry_at>now) {
        if (s->pending && goal.action!=WD_RUN) s->retry_at=0;
        wd_child_close(&s->stage,false);
        wd_child_close(&s->companion,false);
        if (s->pending) s->decision.reason=goal.reason;
        return;
    }
    if (!s->stage.process) {
        s->retry_at=0;
        // Less than one output frame remains in the previous movie.
        // Do not open a second decoder solely to retire it at the next
        // refresh. Prepare the successor now and keep it silent until the
        // real deadline. wd_refresh then resolves the clock and adopts it.
        const Show *queued=s->queued;
        if (s->catching_up && !s->player.process && s->next_kind==WD_VIDEO &&
            queued && queued->restore_intro && queued->timer.running &&
            wd_timer_left(&queued->timer,now)<1000u/(unsigned)fps) {
            prepare_companion(i,s,next_route.run);
            if (s->companion.process) {
                s->decision.reason=WD_STARTING;
                s->blend_wake=queued->timer.deadline;
                return;
            }
        }
        int reserve=(int)reserve_for(s,s->next_kind);
        if (s->early && wd_blend_wait(&s->blend,now)>reserve) {
            // Metadata can reveal a shorter incoming step. Do not retain a
            // second decoder while there is nothing for it to do.
            s->blend_wake=s->blend.end.deadline-s->blend.span-reserve;
            return;
        }
        hr=wd_stage(i,s,app.links,s->pending ? s->wanted : s->saved,next_route.run);
        if (FAILED(hr)) failure(s,hr,s->pending);
        else if (s->transition && s->next_kind==WD_VIDEO)
            wd_child_volume(&s->stage,wd_group_volume(next_route.run));
        else if (!s->transition) {
            s->decision.reason=WD_STARTING;
            prepare_companion(i,s,next_route.run);
        }
        return;
    }
    if (!s->stage.prepared && s->stage.shared->state==WD_PREPARED) {
        uint64_t ready=(uint64_t)InterlockedCompareExchange64(&s->stage.shared->prepared_ms,0,0);
        s->stage.prepared=ready>=s->stage.started && ready<=now ? ready : now;
        if (s->pending && s->next_kind==WD_VIDEO) {
            bool changed=wd_show_media(s->active,&s->stage.shared->source);
            if (changed && s->catching_up && s->queued) {
                correct_return(i,s,now);
                return;
            }
            if (s->catching_up && !align_return(&s->stage,s->hidden.since,s->seek_ms,now)) {
                wd_child_close(&s->stage,false);
                s->blend_wake=now;
                return;
            }
            wd_show_media(s->queued,&s->stage.shared->source);
        }
        if ((s->pending ? s->next_kind : s->kind)==WD_VIDEO && s->stage.prepared>=s->stage.started)
            s->video_reserve=wd_preroll_budget(s->video_reserve,s->stage.prepared-s->stage.started);
    }
    unsigned played=0;
    if (s->transition) {
        if (!blend_ready(s,next_route,now,fps)) return;
        played=s->blend.span;
        if (now>s->blend.end.deadline) played+=(unsigned)(now-s->blend.end.deadline);
    } else {
        if (wd_failed(&s->stage,&hr)) { failure(s,hr,s->pending); return; }
        if (now>stage_deadline(s)) { failure(s,WD_E_TIMEOUT,s->pending); return; }
        LONG state=s->stage.shared->state;
        if (state==WD_PREPARED || (s->catching_up && state==WD_FROZEN))
            wd_child_route(&s->stage,next_route.run,next_route.retain,fps);
        if (s->stage.shared->state!=WD_PLAYING) {
            s->decision.reason=WD_STARTING;
            return;
        }
    }
    if (s->pending) {
        Show *next=s->queued;
        hr=wd_group_write(i,s->wanted,next);
        if (hr==WD_E_STALE && next && next->launch) {
            hr=refresh_launch(i,s);
            if (hr==S_FALSE) return;
            if (FAILED(hr)) {
                wd_clear_stage(s);
                s->error=hr;
                return;
            }
            next=s->queued;
        }
        if (FAILED(hr)) { failure(s,hr,true); return; }
        if (next) next->launch=false;
        if (s->transition) {
            wd_child_close(&s->player,false);
            reset_blend(s);
        }
        free(s->active);
        s->active=next;
        s->queued=nullptr;
        s->saved=s->wanted;
        s->kind=s->next_kind;
        s->pending=false;
        s->catching_up=false;
        s->seek_ms=0;
        s->hidden=(WdHidden){};
        s->failures=0;
    }
    wd_child_close(&s->player,false);
    s->player=s->stage;
    s->resume_at=0;
    if (s->kind==WD_VIDEO) wd_child_volume(&s->player,wd_group_volume(next_route.run));
    s->stage=(WdChild){};
    wd_show_start(s);
    if (played && s->active && s->active->list.info.trigger==WD_TIMED &&
        s->active->list.info.mode!=WD_DAILY) {
        uint64_t duration=s->active->duration;
        wd_timer_set(&s->active->timer,duration>played ? duration-played : 0);
    }
    s->decision=wd_route_for(app.links,i,s->kind,true,now,true).choice;
    s->broken=false;
    s->error=S_OK;
}

void wd_refresh(void)
{
    if (app.restore_base) {
        topology(true);
        app.profile_failed=true;
    }
    if (app.rescan && !app.headless) {
        wd_visibility(app.displays,app.count,app.covered,&app.fullscreen);
        wd_foreground();
    }
    app.rescan=false;
    wd_rule_apply();
    uint64_t now=wd_clock_ms();
    bool repeat=false;
    for (int i=0;i<app.count;i++) {
        if (!owner(i)) continue;
        bool switching=app.change && (app.change->mask&(1u<<i));
        Slot *s=&app.slots[i];
        if (!switching) {
            WdChild ready={},lower={};
            if (s->companion.process && s->queued && s->queued->timer.running &&
                now>=s->queued->timer.deadline) {
                // The outgoing clip expired before its first display. Resolve
                // the cursor again without ever presenting that stale scene.
                ready=s->companion;
                lower=s->stage;
                s->companion=(WdChild){};
                s->stage=(WdChild){};
                WdHidden hidden=s->hidden;
                wd_clear_stage(s);
                s->hidden=hidden;
                s->hidden.running=true;
            }
            follow_time(i,now);
            if (ready.process && !keep_pair(s,lower,ready,now)) {
                if (lower.process) wd_child_close(&lower,false);
                adopt_companion(s,ready);
            }
            playlist_tick(i,now);
        }
        else if (app.slots[i].active) wd_timer_due(&app.slots[i].active->timer,now,false);
        reconcile(i,now);
        if (!switching && !s->pending) {
            WdChild ready=s->companion;
            s->companion=(WdChild){};
            playlist_tick(i,now);
            adopt_companion(s,ready);
            // A short step can already be within preroll after promotion.
            if (app.slots[i].pending) repeat=true;
        }
    }
    app.refresh=repeat;
    wd_layout_pump(now);
    if (app.restore_base) app.refresh=true;
    else if (!app.change && app.desired_profile!=app.temporary && !app.profile_failed) wd_rule_apply();
    notify();
}

static HRESULT assign(int i,WdAssignment a)
{
    if (!app.displays[i].key[0]) return WD_E_DISPLAY;
    Slot *s=&app.slots[i];
    if (!a.id) {
        HRESULT hr=wd_group_write(i,(WdAssignment){},nullptr);
        if (SUCCEEDED(hr)) {
            unsigned members=app.links[i].members;
            wd_reset_slot(s);
            for (int j=0;j<app.count;j++) if (members&(1u<<j))
                app.links[j]=(Link){.owner=j,.members=1u<<j};
        }
        return hr;
    }
    WdSource *source=calloc(1,sizeof(*source));
    if (!source) return E_OUTOFMEMORY;
    HRESULT hr=wd_store_get(app.db,a.id,source);
    if (SUCCEEDED(hr)) {
        wd_clear_stage(s);
        s->next_kind=source->kind;
        s->next_media_ms=source->duration>0 ? (uint64_t)source->duration/WD_MS_100NS : 0;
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

static int appearance(void)
{
    if (!app.appearance) {
        app.appearance=wd_system_theme();
        if (!app.appearance) app.appearance=WD_LIGHT;
    }
    return app.appearance;
}

HRESULT wd_show_load(WdPlayback playing,int64_t asset,Show **out)
{
    Show *show=calloc(1,sizeof(*show));
    if (!show) return E_OUTOFMEMORY;
    HRESULT hr=wd_list_load(app.db,playing.id,&show->list);
    WdListInfo *info=&show->list.info;
    if (FAILED(hr) || !info->count) { free(show); return FAILED(hr) ? hr : WD_E_LIST; }
    int start=-1;
    show->direction=1;
    if (info->trigger==WD_ON_THEME) {
        show->marker=appearance();
        // A manual override lasts until the next theme transition. Reloading
        // the library or reattaching a display is not a transition.
        if (playing.marker==show->marker && playing.revision==info->revision)
            start=playing.position;
        else start=app.appearance==WD_DARK && info->count>1 ? 1 : 0;
    } else if (info->mode==WD_DAILY) {
        unsigned wait;
        start=show->daily=wd_schedule(show->list.steps,info->count,local_ms(),&wait);
    } else if (playing.revision==info->revision) start=playing.position;
    else if (playing.revision) {
        for (unsigned j=0;j<info->count;j++) if (show->list.steps[j].asset==asset) {
            start=(int)j;
            break;
        }
    }
    if (info->trigger==WD_ON_SIGNIN) {
        if (!app.signin) app.signin=wd_signin_time();
        show->marker=app.signin ? app.signin : playing.marker;
        if (start>=0 && playing.marker>WD_DARK && app.signin && playing.marker!=app.signin)
            start=(start+1)%(int)info->count;
    }
    uint32_t seed=playing.revision ? playing.seed : (uint32_t)wd_clock();
    if (!wd_sequence(&show->sequence,info->count,info->mode,seed,start)) {
        free(show);
        return WD_E_LIST;
    }
    *out=show;
    return S_OK;
}

static HRESULT begin_list(int i,WdPlayback playing)
{
    Show *show=nullptr;
    HRESULT hr=wd_show_load(playing,app.slots[i].saved.id,&show);
    return FAILED(hr) ? hr : queue_step(i,show);
}

static HRESULT move_list(int i,int direction)
{
    Slot *s=&app.slots[i];
    Show *show=malloc(sizeof(*show));
    if (!show) return E_OUTOFMEMORY;
    *show=*s->active;
    show->tried=0;
    show->restore_intro=0;
    if (direction) {
        if (!wd_advance(&show->sequence,direction)) { free(show); return WD_E_REJECT; }
        show->direction=direction;
        show->ended=false;
        show->timer=(WdTimer){};
    } else {
        wd_timer_due(&show->timer,wd_clock_ms(),false);
        show->preserve=true;
    }
    return queue_step(i,show);
}

// The old assignment remains visible while we skip bad files. Bound the total
// number of attempts even if a playlist consists entirely of unavailable media.
static void reject_step(Slot *s,HRESULT hr)
{
    Show *show=s->queued;
    bool transition=s->transition,early=s->early,held=!s->blend.end.running;
    s->queued=nullptr;
    wd_clear_stage(s);
    s->error=hr;
    if (!show->preserve && hr!=WD_E_STALE && hr!=WD_E_STORE && hr!=E_OUTOFMEMORY &&
        ++show->tried<show->list.info.count && wd_advance(&show->sequence,show->direction)) {
        int i=(int)(s-app.slots);
        HRESULT next=queue_step(i,show);
        if (SUCCEEDED(next)) {
            uint64_t now=wd_clock_ms();
            if (transition) {
                plan_blend(s,now,early);
                // A failed asynchronous load may report after Pause. Do not
                // consume any playlist time while looking for its successor.
                if (held && s->transition) blend_activity(s,now,false);
            }
            s->retry_at=now+50;
            return;
        }
        s->error=next;
    } else free(show);
    if (s->active && (early || !wd_timer_left(&s->active->timer,wd_clock_ms())))
        s->active->ended=true;
}

static HRESULT next_daily(int i,unsigned boundary)
{
    const Show *active=app.slots[i].active;
    Show *next=malloc(sizeof(*next));
    if (!next) return E_OUTOFMEMORY;
    *next=*active;
    next->restore_intro=0;
    unsigned wait;
    next->daily=wd_schedule(next->list.steps,next->list.info.count,boundary,&wait);
    if (next->daily<0 || !wd_sequence(&next->sequence,next->list.info.count,WD_DAILY,0,next->daily)) {
        free(next);
        return WD_E_LIST;
    }
    next->tried=0;
    next->timer=(WdTimer){};
    next->direction=1;
    return queue_step(i,next);
}

// Queue positions while both hosts are still held. The ordinary route
// change releases them together after the two gain envelopes have been set.
static bool seek_layer(WdChild *child,uint64_t at,int64_t clock_ms)
{
    const WdChannel *ch=child->shared;
    if (!ch) return false;
    if (ch->source.kind==WD_PHOTO) return ch->state==WD_FROZEN || ch->state==WD_PREPARED;
    int64_t duration=ch->source.duration/WD_MS_100NS;
    return duration>0 && wd_child_seek(child,at%(uint64_t)duration,clock_ms);
}

// While every member of an output group is hidden, the event loop does
// no playlist work. Save the original cursor once. Rebuild only the one
// or two scenes that actually belong on screen when the group returns.
static void follow_time(int i,uint64_t now)
{
    Slot *s=&app.slots[i];
    Show *show=s->active;
    WdHidden *hidden=&s->hidden;
    if (!app.prefs.sync_hidden || !s->saved.id || s->broken ||
        (s->pending && !s->early && !s->catching_up)) {
        *hidden=(WdHidden){};
        return;
    }
    bool timed=show && !show->ended && show->list.info.count>1 &&
        show->list.info.trigger==WD_TIMED;
    if (!timed && s->kind!=WD_VIDEO) return;
    Route route=wd_route_for(app.links,i,WD_VIDEO,true,now,false);
    bool covered=app.manual==WD_AUTO && !route.run &&
        (route.choice.reason==WD_COVERED || route.choice.reason==WD_GAME_ACTIVE);
    if (s->catching_up) {
        if (route.run) return;
        // The user covered the desktop again before the seek completed.
        // Keep the original cursor, with no intermediate playlist write.
        WdHidden prior=*hidden;
        prior.running=true;
        wd_clear_stage(s);
        *hidden=prior;
    }
    int64_t clock_ms=(int64_t)now;
    if (!hidden->running && !hidden->elapsed) {
        if (!covered || !s->player.shared) return;
        s->hidden_suspended=false;
        WdChannel *ch=s->player.shared;
        s->hidden_length=ch->source.duration>0 ? (uint64_t)ch->source.duration/WD_MS_100NS : 0;
        s->hidden_position=0;
        if (s->kind==WD_VIDEO && s->hidden_length) {
            // The displayed PTS is quantized to a frame (and possibly a
            // lower FPS cap). Reusing it on each hide gradually loses time.
            int64_t base=InterlockedCompareExchange64(&ch->media_origin_ms,0,0);
            LONG state=ch->state;
            s->hidden_position=(state==WD_PLAYING || state==WD_SEEKING) && clock_ms>=base ?
                (uint64_t)(clock_ms-base)%s->hidden_length :
                (uint64_t)InterlockedCompareExchange64(&ch->position,0,0)/WD_MS_100NS;
        }
        s->hidden_left=0;
        if (timed) {
            const WdTimer *end=s->early ? &s->blend.end : &show->timer;
            s->hidden_left=wd_timer_left(end,now);
            hidden->elapsed=wd_timer_overrun(end,&show->sequence,now);
        }
    }
    if (!route.run && !covered) s->hidden_suspended=true;
    wd_hidden_clock(hidden,now,covered);
    if (!route.run || !hidden->elapsed) return;
    uint64_t elapsed=hidden->elapsed;
    if (s->player.shared && !s->hidden_suspended && elapsed<1000u/(unsigned)wd_limit(app.prefs) &&
        (!timed || elapsed<s->hidden_left)) {
        // A window passing over the desktop for less than a frame needs no
        // seek. Keep the existing decoder's time base and count the gap on
        // both sides of any live fade. Repeated short holds must not drift.
        wd_child_keep_time(&s->player);
        if (timed) {
            WdTimer *end=s->early ? &s->blend.end : &show->timer;
            wd_timer_set(end,s->hidden_left-elapsed);
            if (!s->early) wd_timer_due(end,now,true);
            else if (s->blend.started) {
                s->blend_at+=(int64_t)elapsed*WD_MS_100NS;
                wd_child_keep_time(&s->stage);
            }
        }
        *hidden=(WdHidden){};
        return;
    }
    uint64_t seek=wd_media_after(s->hidden_position,elapsed,s->hidden_length);
    bool pair=timed && s->early && s->queued && !s->blend.end.running &&
              show->sequence.mode!=WD_DAILY;
    if (pair && elapsed<s->hidden_left) {
        uint64_t left=s->hidden_left-elapsed;
        // Keep a prepared but not yet due layer asleep. Once the fade is
        // due, seek its upper layer first so a fallback can discard it.
        bool waiting=!s->blend.started && left>=s->blend.span;
        bool ready=waiting || (left<=s->blend.span && seek_layer(&s->stage,s->blend.span-left,clock_ms));
        if (ready && seek_layer(&s->player,seek,clock_ms)) {
            wd_timer_set(&s->blend.end,left);
            if (!waiting) {
                // The media cursor loops. The fade itself never wraps.
                s->blend.started=true;
                s->blend_at=(int64_t)(s->blend.span-left)*WD_MS_100NS;
                show->restore_intro=0;
            }
            *hidden=(WdHidden){};
            return;
        }
    }
    if (s->early && (!pair || elapsed<s->hidden_left)) wd_clear_stage(s);
    HRESULT hr=S_OK;
    if (show) {
        Show *next=malloc(sizeof(*next));
        if (!next) { *hidden=(WdHidden){}; s->error=E_OUTOFMEMORY; return; }
        *next=*show;
        next->tried=next->restore_intro=0;
        next->preserve=true;
        if (timed) {
            WdMoment m;
            if (!wd_follow(&m,show->list.steps,show->list.media_ms,&show->sequence,
                           s->hidden_position,s->hidden_left,elapsed,app.prefs.fade_ms,local_ms())) {
                free(next);
                *hidden=(WdHidden){};
                s->error=WD_E_LIST;
                return;
            }
            next->sequence=m.at;
            next->preserve=false;
            next->ended=m.ended;
            next->duration=m.duration;
            next->direction=1;
            next->restore_intro=m.intro_ms;
            next->restore_next=m.incoming;
            if (next->sequence.mode==WD_DAILY) next->daily=wd_current(&next->sequence);
            wd_timer_set(&next->timer,m.left);
            if (!next->ended) wd_timer_due(&next->timer,now,true);
            seek=m.position_ms;
        }
        if (s->early) {
            // The outgoing step ended under cover. If the upper layer is
            // now the required step, promote it after its first new frame.
            // Keep the normal persisted cursor and failure handling.
            if (wd_current(&next->sequence)==wd_current(&s->queued->sequence) &&
                next->sequence.seed==s->queued->sequence.seed &&
                seek_layer(&s->stage,seek,clock_ms)) {
                reset_blend(s);
                free(s->queued);
                s->queued=next;
                s->stage.started=now;
                s->catching_up=true;
                s->seek_ms=seek;
                return;
            }
            wd_clear_stage(s);
        }
        if (wd_current(&next->sequence)==wd_current(&show->sequence) &&
            next->sequence.seed==show->sequence.seed &&
            (s->kind==WD_PHOTO || wd_child_seek(&s->player,seek,clock_ms))) {
            // Same playlist item. A photo is already correct. A resident
            // video can seek without replacing its decoder or its windows.
            *show=*next;
            show->preserve=false;
            free(next);
            *hidden=(WdHidden){};
            return;
        }
        hr=queue_step(i,next);
    } else if (wd_child_seek(&s->player,seek,clock_ms)) {
        *hidden=(WdHidden){};
        return;
    } else hr=assign(i,s->saved);
    if (SUCCEEDED(hr)) {
        s->catching_up=true;
        s->seek_ms=seek;
    } else {
        *hidden=(WdHidden){};
        s->error=hr;
    }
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
    bool visible=!s->pending && s->player.process && wd_route_for(app.links,i,WD_VIDEO,true,now,false).run!=0;
    if (!visible || s->player.shared->state!=WD_PLAYING) {
        // A visible in-place seek is already on the playlist clock. Wait
        // for its status event before trying to prepare a second decoder.
        if (!visible) wd_timer_due(&show->timer,now,false);
        return;
    }
    HRESULT hr=S_OK;
    bool early=false;
    if (show->list.info.trigger==WD_ON_SIGNIN) return;
    if (show->list.info.trigger==WD_ON_THEME) {
        if (show->marker==appearance()) return;
        show->marker=app.appearance;
        hr=begin_list(i,(WdPlayback){.id=show->list.info.id});
    } else if (show->list.info.mode==WD_DAILY) {
        unsigned wait,local=local_ms();
        int target=wd_schedule(show->list.steps,show->list.info.count,local,&wait);
        if (target<0) { show->ended=true; s->error=WD_E_LIST; return; }
        show->timer=(WdTimer){.running=true,.deadline=now+wait};
        if (show->daily!=target) {
            show->daily=target;
            hr=begin_list(i,(WdPlayback){.id=show->list.info.id});
        } else if (wait<=preroll(s)) {
            hr=next_daily(i,(local+wait)%WD_DAY);
            early=true;
        } else return;
    } else if (wd_timer_due(&show->timer,now,true) || wd_timer_left(&show->timer,now)<=preroll(s)) {
        if (show->sequence.mode==WD_ONCE && show->sequence.cursor+1==show->sequence.count) {
            show->ended=true;
            wd_timer_set(&show->timer,0);
            return;
        }
        hr=move_list(i,1);
        early=true;
    } else return;
    if (FAILED(hr)) {
        s->error=hr;
        show->ended=true;
    } else plan_blend(s,now,early);
}

static void status(WdStatus *r,HRESULT result)
{
    *r=(WdStatus){.result=result,.manual=app.manual,.prefs=app.prefs,.pid=GetCurrentProcessId(),
        .topology=app.topology,.count=app.count,.total=app.total,.safe=app.safe,
        .battery=app.battery,.locked=inactive(),.switching=app.change ? app.change->mask : 0,
        .temporary=app.temporary,.rule_id=app.rule_id,.key_conflicts=app.key_conflicts,
        .update=app.upgrade.view};
    for (int i=0;i<app.count;i++) {
        Link *link=&app.links[i];
        Slot *s=&app.slots[link->owner];
        WdChild *c=&s->player;
        WdScreen *a=&r->screen[i];
        *a=(WdScreen){.bounds=app.displays[i].bounds,.asset=s->saved,
            .pending=s->pending && !s->early ? s->wanted.id : 0,.reason=s->decision.reason,
            .error=s->error,.rule=app.reactions[i],
            .covered=app.covered[i],.primary=app.displays[i].primary,.available=app.displays[i].key[0]!=0};
        if (s->active) {
            a->playlist=s->active->list.info.id;
            a->position=1u+(unsigned)wd_current(&s->active->sequence);
            a->steps=s->active->list.info.count;
            a->remaining=wd_timer_left(s->early ? &s->blend.end : &s->active->timer,wd_clock_ms());
            a->ended=s->active->ended;
        }
        if (s->queued && !s->early) a->queued_list=s->queued->list.info.id;
        if (s->transition && s->stage.shared) {
            WdChannel *h=s->stage.shared;
            a->incoming=s->wanted.id;
            a->incoming_pid=GetProcessId(s->stage.process);
            if (s->stage.prepared>=s->stage.started)
                a->incoming_prepare_ms=s->stage.prepared-s->stage.started;
            a->overlap_ms=s->blend.started ? s->blend.span : 0;
            a->opacity=(unsigned)h->opacity;
            a->incoming_frames=InterlockedCompareExchange64(&h->displayed[i],0,0);
            a->incoming_ms=InterlockedCompareExchange64(&h->position,0,0)/WD_MS_100NS;
            if ((unsigned)i==app.prefs.speaker && h->sound==WD_SOUND_PLAYING) {
                a->incoming_audio=InterlockedCompareExchange64(&h->audio_frames,0,0);
                a->incoming_gain=(unsigned)h->gain;
            }
        }
        a->media_ms=s->resume_at/WD_MS_100NS;
        a->members=link->members;
        a->layout=link->mode;
        if (app.change && (app.change->mask&(1u<<i))) {
            a->pending=app.change->rows[i].asset.id;
            a->queued_list=app.change->rows[i].playing.id;
            a->reason=WD_STARTING;
        } else if (a->reason!=WD_STARTING && !s->pending) a->reason=link->decision.reason;
        if (!a->available) a->reason=WD_OFFLINE;
        else if (!c->process && FAILED(s->error) && !s->pending &&
                 s->decision.action==WD_RUN) a->reason=WD_FAILURE;
        if (c->process && ((unsigned)c->shared->attached&(1u<<i))) {
            a->pid=GetProcessId(c->process);
            a->vendor=c->shared->vendor;
            a->device=c->shared->device;
            a->codec=c->shared->codec;
            a->media_ms=InterlockedCompareExchange64(&c->shared->position,0,0)/WD_MS_100NS;
            a->start_ms=InterlockedCompareExchange64(&c->shared->first_position,0,0)/WD_MS_100NS;
            if ((unsigned)i==app.prefs.speaker) {
                a->sound=(WdSound)c->shared->sound;
                if (a->sound==WD_SOUND_PLAYING) a->gain=(unsigned)c->shared->gain;
                a->sound_error=(HRESULT)c->shared->sound_error;
                a->audio_frames=(uint64_t)InterlockedCompareExchange64(&c->shared->audio_frames,0,0);
            }
            a->frames=InterlockedCompareExchange64(&c->shared->displayed[i],0,0);
            a->requests=InterlockedCompareExchange64(&c->shared->requests,0,0);
            a->first_us=InterlockedCompareExchange64(&c->shared->first_us,0,0);
        }
        wd_copy(a->label,WD_LEN(a->label),app.displays[i].label);
    }
}

static bool edit_base(const WdCommand *c)
{
    if (!app.temporary && !(app.change && app.change->temporary && app.change->profile)) return false;
    return c->op==WD_SET || c->op==WD_CLEAR || c->op==WD_GROUP || c->op==WD_PROFILE ||
           c->op==WD_CLEAR_ALL || c->op==WD_PLAY_LIST || c->op==WD_STOP_LIST;
}

static HRESULT execute(const WdCommand *c)
{
    int i=c->index;
    if (edit_base(c)) return wd_base_edit(c);
    if (c->op==WD_SET || c->op==WD_CLEAR || c->op==WD_NEXT || c->op==WD_CANCEL ||
        c->op==WD_PLAY_LIST || c->op==WD_STOP_LIST || c->op==WD_PREVIOUS) {
        if (i>=app.count || (c->topology && c->topology!=app.topology)) return WD_E_DISPLAY;
        if (app.change && (app.change->mask&(1u<<i))) wd_layout_cancel(S_OK);
        i=app.links[i].owner;
    }
    switch (c->op) {
    case WD_STATUS: return S_OK;
    case WD_CHECK_UPDATES:
    case WD_DOWNLOAD_UPDATE:
    case WD_INSTALL_UPDATE:
    case WD_LATER_UPDATE: return wd_upgrade_command(c->op,true);
    case WD_BINDINGS: return wd_controls_load();
    case WD_GROUP: case WD_PROFILE: return wd_layout_request(c,false);
    case WD_OPEN: return library();
    case WD_SET: return assign(i,c->asset);
    case WD_CLEAR: return assign(i,(WdAssignment){});
    case WD_CANCEL:
        wd_clear_stage(&app.slots[i]);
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
            for (int j=0;j<app.count;j++) {
                Slot *s=&app.slots[j];
                if (migrate || c->prefs.fade_ms!=app.prefs.fade_ms || !c->prefs.sync_hidden)
                    wd_child_close(&s->companion,false);
                if (s->early && (migrate || (!s->blend.started && c->prefs.fade_ms!=app.prefs.fade_ms)))
                    wd_clear_stage(s);
                else if (migrate && s->transition) reset_blend(s);
            }
            if (c->prefs.unload_seconds!=app.prefs.unload_seconds) {
                for (int j=0;j<app.count;j++) {
                    app.links[j].decision.deadline=0;
                    if (app.change) app.change->links[j].decision.deadline=0;
                }
            }
            if (app.prefs.sound && (!c->prefs.sound || app.prefs.speaker!=c->prefs.speaker) &&
                app.prefs.speaker<(unsigned)app.count)
                wd_child_volume(&app.slots[app.links[app.prefs.speaker].owner].player,0);
            bool schedule=c->prefs.updates!=app.prefs.updates;
            app.prefs=c->prefs;
            if (schedule) wd_upgrade_schedule();
            if (migrate) for (int j=0;j<app.count;j++) {
                if (!owner(j)) continue;
                Slot *slot=&app.slots[j];
                if (slot->pending && slot->next_kind==WD_VIDEO) wd_child_close(&slot->stage,false);
                if (!slot->pending && slot->saved.id && slot->kind==WD_VIDEO)
                    (slot->active ? move_list(j,0) : assign(j,slot->saved));
            }
        } else if (change) wd_autostart(app.prefs.autostart);
        app.rescan=true;
        return hr;
    }
    case WD_PLAY_LIST: {
        HRESULT hr=begin_list(i,(WdPlayback){.id=c->asset.id});
        if (SUCCEEDED(hr)) app.slots[i].queued->launch=true;
        return hr;
    }
    case WD_STOP_LIST: {
        Slot *s=&app.slots[i];
        if (!s->active && !s->queued) return WD_E_REJECT;
        HRESULT hr=wd_group_write(i,s->saved,nullptr);
        if (SUCCEEDED(hr)) {
            wd_clear_stage(s);
            free(s->active);
            s->active=nullptr;
            s->error=S_OK;
        }
        return hr;
    }
    case WD_PREVIOUS:
    case WD_NEXT: {
        if (app.slots[i].active) {
            HRESULT hr=move_list(i,c->op==WD_NEXT ? 1 : -1);
            if (SUCCEEDED(hr)) plan_blend(&app.slots[i],wd_clock_ms(),false);
            return hr;
        }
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
            if (!owner(j)) continue;
            Slot *s=&app.slots[j];
            if (c->asset.id && s->saved.id==c->asset.id) {
                if (app.temporary) {
                    if (s->active) move_list(j,0);
                    else assign(j,s->saved);
                } else restore(j);
            }
            else if (s->queued || (s->active && !s->pending)) {
                Show *show=s->queued ? s->queued : s->active;
                WdListInfo *info=&show->list.info;
                WdPlayback p={info->id,info->revision,wd_current(&show->sequence),show->sequence.seed,show->marker};
                WdPlaylist check;
                HRESULT hr=wd_list_load(app.db,p.id,&check);
                if (FAILED(hr)) { wd_clear_stage(s); s->error=hr; }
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
        wd_layout_cancel(S_OK);
        for (int j=0;j<app.count;j++) {
            if (!owner(j)) continue;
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

void wd_dispatch(const WdCommand *c,WdStatus *r)
{
    bool deferred=edit_base(c);
    HRESULT hr=execute(c);
    if (c->op!=WD_STATUS && c->op!=WD_OPEN && c->op!=WD_QUIT) wd_refresh();
    if (r) {
        status(r,hr);
        r->deferred=deferred && SUCCEEDED(hr);
    }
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
    AppendMenuW(menu,MF_STRING,MENU_UPDATES,L"Обновления");
    AppendMenuW(menu,MF_STRING,MENU_ABOUT,L"О программе");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,MENU_EXIT,L"Выйти из WallpaperDesk");
    POINT point;
    GetCursorPos(&point);
    SetForegroundWindow(app.window);
    UINT id=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,point.x,point.y,app.window,nullptr);
    DestroyMenu(menu);
    PostMessageW(app.window,WM_NULL,0,0);
    if (id==MENU_OPEN) library();
    if (id==MENU_UPDATES) library_page(3);
    if (id==MENU_ABOUT) library_page(4);
    if (id==MENU_EXIT) app.ending=true;
    if (id==MENU_NEXT) wd_dispatch(&(WdCommand){.op=WD_NEXT},nullptr);
    if (id==MENU_SOUND) {
        WdSettings prefs=app.prefs;
        prefs.sound=!prefs.sound;
        wd_dispatch(&(WdCommand){.op=WD_PREFS,.prefs=prefs},nullptr);
    }
    if (id==MENU_AUTO || id==MENU_HOLD || id==MENU_UNLOAD)
        wd_dispatch(&(WdCommand){.op=WD_GLOBAL,.manual=id==MENU_HOLD ? WD_PAUSE :
                                id==MENU_UNLOAD ? WD_UNLOAD : WD_AUTO},nullptr);
}

static void CALLBACK window_event(HWINEVENTHOOK hook,DWORD event,HWND w,LONG obj,LONG child,DWORD tid,DWORD tick)
{
    (void)hook; (void)tid; (void)tick;
    if (app.hook_pending || (app.refresh && app.rescan)) return;
    if ((!w && event!=EVENT_SYSTEM_DESKTOPSWITCH) || inactive() || app.manual==WD_UNLOAD ||
        (event>=EVENT_OBJECT_CREATE && (obj!=OBJID_WINDOW || child!=CHILDID_SELF)) ||
        (w && (GetWindowLongPtrW(w,GWL_STYLE)&WS_CHILD))) return;
    if (!app.bindings.count && !app.prefs.pause_covered && app.prefs.preset!=WD_GAME) return;
    bool active=app.bindings.count!=0;
    for (int i=0;i<app.count;i++) {
        Slot *s=&app.slots[i];
        if ((s->saved.id && (s->active || s->kind==WD_VIDEO || app.prefs.preset==WD_GAME)) || s->pending) active=true;
    }
    if (!active) return;
    app.hook_pending=true;
    // Queue the first scan immediately. A continuous drag still has only
    // one timer, and gets a final scan for the last window position.
    unsigned gap=event==EVENT_SYSTEM_FOREGROUND ? 15 : 45;
    if ((!last_window_scan || wd_clock_ms()-last_window_scan>=gap) &&
        PostMessageW(app.window,REFRESH,0,0)) return;
    if (!SetTimer(app.window,TIMER_WINDOWS,gap,nullptr)) {
        app.hook_pending=false;
        app.refresh=app.rescan=true;
    }
}

static void window_scan(void)
{
    last_window_scan=wd_clock_ms();
    app.hook_pending=false;
    app.refresh=app.rescan=true;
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
    case REFRESH:
        if (app.hook_pending) window_scan();
        return 0;
    case WM_HOTKEY:
        wd_hotkey(wp,lp);
        return 0;
    case WM_TIMER:
        KillTimer(window,wp);
        if (wp==TIMER_CLEAN && completed_token) {
            wd_upgrade_clean(completed_token);
            completed_token=0;
        }
        if (wp==TIMER_CLOSE) app.ending=true;
        if (wp==TIMER_WINDOWS) window_scan();
        if (wp==TIMER_DISPLAY || wp==TIMER_EXPLORER) {
            topology(wp==TIMER_EXPLORER);
            app.refresh=true;
        }
        return 0;
    case TRAY_MESSAGE:
        if (LOWORD(lp)==NIN_BALLOONUSERCLICK) library_page(3);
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
        for (int i=0;i<app.count;i++) {
            Slot *s=&app.slots[i];
            if (s->early && s->active->list.info.mode==WD_DAILY) wd_clear_stage(s);
        }
        app.refresh=true;
        return 0;
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
    case WM_SETTINGCHANGE:
        app.appearance=0;
        SetTimer(window,TIMER_DISPLAY,180,nullptr);
        return 0;
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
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

#ifdef WD_CLOCK_TEST
#include "clock_events.h"
void wd_clock_handlers(WINEVENTPROC *event,WNDPROC *window)
{
    *event=window_event;
    *window=controller_proc;
}
#endif

static void sooner(uint64_t *deadline,uint64_t other)
{
    if (other && (!*deadline || *deadline>other)) *deadline=other;
}

static void loop(void)
{
    while (!app.ending) {
        if (app.refresh) wd_refresh();
        if (app.refresh) continue;
        wd_upgrade_tick();
        HANDLE events[3+6*WD_MAX_OUTPUTS]={wd_server_event(app.server)};
        DWORD n=1;
        // A start operation and a running library are mutually exclusive.
        HANDLE library_event=app.library_start ? app.library_start : app.library;
        if (library_event) events[n++]=library_event;
        DWORD upgrade_index=n;
        if (app.updater) events[n++]=app.updater;
        uint64_t deadline=wd_server_timeout(app.server);
        if (!app.updater) sooner(&deadline,app.check_at);
        for (int i=0;i<app.count;i++) {
            if (app.change) {
                WdChild *stage=&app.change->slots[i].stage;
                if (stage->process) {
                    events[n++]=stage->process;
                    events[n++]=stage->status;
                    sooner(&deadline,stage->started+WD_READY_MS+1);
                }
            }
            Slot *s=&app.slots[i];
            if (s->player.process) {
                events[n++]=s->player.process;
                events[n++]=s->player.status;
                sooner(&deadline,s->decision.deadline);
            }
            if (s->stage.process) {
                events[n++]=s->stage.process;
                events[n++]=s->stage.status;
                if (!s->transition || s->stage.shared->state==WD_LOADING)
                    sooner(&deadline,stage_deadline(s)+1);
            }
            sooner(&deadline,s->blend_wake);
            if (s->active && s->active->timer.running && !s->pending && !s->active->ended &&
                s->player.shared && s->player.shared->state==WD_PLAYING) {
                unsigned lead=preroll(s);
                uint64_t end=s->active->timer.deadline;
                sooner(&deadline,end>lead ? end-lead : 1);
            }
            if (s->retry_at && (s->pending || (s->decision.action==WD_RUN && !s->broken)))
                sooner(&deadline,s->retry_at);
        }
        uint64_t now=wd_clock_ms();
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
            if (wd_server_timeout(app.server) && wd_clock_ms()>=wd_server_timeout(app.server))
                wd_server_pump(app.server);
            app.refresh=true;
        } else if (app.updater && result==WAIT_OBJECT_0+upgrade_index) {
            wd_upgrade_result();
            notify();
        } else if (library_event && result==WAIT_OBJECT_0+1) {
            if (app.library_start) collect_library(false);
            else {
                CloseHandle(app.library);
                app.library=nullptr;
            }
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
    HRESULT database=S_OK;
    if (!app.window || !(app.job=wd_job()) || !(app.db=wd_store_open_result(&database)) ||
        !(app.server=wd_server_open(wd_dispatch))) {
        if (!silent && !app.headless)
            MessageBoxW(nullptr,FAILED(database) && database!=WD_E_STORE ? wd_error(database) :
                L"Не удалось открыть библиотеку или канал управления.",WD_ID,MB_ICONERROR);
        return 4;
    }
    app.prefs=wd_store_prefs(app.db);
    wd_upgrade_schedule();
    if (!app.headless) power();
    topology(true);
    wd_controls_load();
    listen();
    tray(NIM_ADD);
    if (completed_token && !app.headless) {
        app.upgrade.view.state=completed_ok ? WD_UP_DONE : WD_UP_FAILED;
        app.check_at=app.prefs.updates==WD_UPDATE_MANUAL ? 0 : wd_clock_ms()+1000ULL*WD_CHECK_INTERVAL;
        SetTimer(app.window,TIMER_CLEAN,2500,nullptr);
        NOTIFYICONDATAW notice={.cbSize=sizeof(notice),.hWnd=app.window,.uID=ID_TRAY,
            .uFlags=NIF_INFO,.dwInfoFlags=completed_ok ? NIIF_INFO : NIIF_WARNING};
        wd_copy(notice.szInfoTitle,WD_LEN(notice.szInfoTitle),WD_PRODUCT);
        wd_copy(notice.szInfo,WD_LEN(notice.szInfo),completed_ok ? L"Обновление установлено." :
                L"Не удалось установить обновление. Проверьте настройки обновлений.");
        Shell_NotifyIconW(NIM_MODIFY,&notice);
    }
    wd_refresh();
    if (!silent && FAILED(library()) && !app.headless)
        MessageBoxW(nullptr,L"Не найдено окно библиотеки. Распакуйте все файлы приложения вместе.",
                    WD_ID,MB_ICONERROR);
    loop();
    wd_upgrade_end();
    unlisten();
    wd_controls_close();
    tray(NIM_DELETE);
    wd_server_close(app.server);
    collect_library(true);
    HWND ui=library_window();
    if (ui) PostMessageW(ui,WM_CLOSE,0,0);
    wd_layout_cancel(S_OK);
    for (int i=0;i<app.count;i++) wd_reset_slot(&app.slots[i]);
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
    if (args && (argc==3 || (argc==4 && !wcscmp(args[3],L"--tray"))) &&
        (!wcscmp(args[1],L"--updated") || !wcscmp(args[1],L"--update-failed")) &&
        wcslen(args[2])==16 && wcsspn(args[2],L"0123456789abcdef")==16) {
        completed_token=wcstoull(args[2],nullptr,16);
        completed_ok=!wcscmp(args[1],L"--updated");
        silent=argc==4;
    }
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
