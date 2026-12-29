#include "control.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>

void wd_rule_select(const WCHAR *path,unsigned mask)
{
    mask&=(1u<<app.count)-1;
    const WdRule *r=mask ? wd_rule_match(&app.bindings,path) : nullptr;
    int64_t profile=r ? r->profile : 0;
    int64_t id=r ? r->id : 0;
    if (app.rule_id!=id || app.desired_profile!=profile) app.profile_failed=false;
    app.rule_id=id;
    app.desired_profile=profile;
    for (int i=0;i<app.count;i++)
        app.reactions[i]=r && (mask&(1u<<i)) ? r->reaction : WD_RULE_DEFAULT;
}

static unsigned covered_by(HWND w)
{
    RECT rect;
    if (FAILED(DwmGetWindowAttribute(w,DWMWA_EXTENDED_FRAME_BOUNDS,&rect,sizeof(rect))) &&
        !GetWindowRect(w,&rect)) return 0;
    unsigned mask=0;
    for (int i=0;i<app.count;i++) {
        RECT panel=wd_native(app.displays[i].bounds),overlap;
        if (IntersectRect(&overlap,&rect,&panel)) mask|=1u<<i;
    }
    return mask;
}

void wd_foreground(void)
{
    if (!app.bindings.count || app.safe || app.locked || app.disconnected || app.sleeping || app.display_off) {
        wd_rule_select(nullptr,0);
        return;
    }
    HWND w=GetForegroundWindow();
    DWORD pid=0;
    if (!w || !GetWindowThreadProcessId(w,&pid) || pid==GetCurrentProcessId() ||
        !IsWindowVisible(w) || IsIconic(w) || w==GetShellWindow()) {
        wd_rule_select(nullptr,0);
        return;
    }
    unsigned mask=covered_by(w);
    HANDLE process=mask ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid) : nullptr;
    WCHAR *path=process ? malloc(WD_PATH*sizeof(WCHAR)) : nullptr;
    DWORD size=WD_PATH;
    // Access only the foreground process. Do not retain, publish or log its
    // path. If access is denied, use the normal playback policy.
    bool known=path && QueryFullProcessImageNameW(process,0,path,&size) && size<WD_PATH;
    wd_rule_select(known ? path : nullptr,mask);
    free(path);
    if (process) CloseHandle(process);
}

void wd_rule_apply(void)
{
    if (app.change) {
        if (!app.change->temporary || app.change->profile==app.desired_profile) return;
        wd_layout_cancel(S_OK);
    }
    if (app.temporary==app.desired_profile || app.profile_failed || !app.count) return;
    if (!app.temporary) {
        // Finish a user's in-flight assignment first. It becomes part of the
        // baseline to which we will return after this foreground window.
        for (int i=0;i<app.count;i++) if (app.slots[i].pending) return;
    }
    WdCommand c={.op=WD_PROFILE,.asset={.id=app.desired_profile},.topology=app.topology};
    HRESULT hr=wd_layout_request(&c,true);
    if (FAILED(hr)) {
        app.profile_failed=true;
        // A bad or removed image must not strand the previous temporary
        // profile on the desktop. Recover each base display independently.
        if (app.temporary) app.restore_base=app.refresh=true;
        for (int i=0;i<app.count;i++) if (owner(i)) app.slots[i].error=hr;
    }
}

void wd_controls_close(void)
{
    for (unsigned i=0;i<app.bindings.key_count;i++)
        if (app.registered&(1u<<i)) UnregisterHotKey(app.window,WD_HOTKEY_FIRST+(int)i);
    app.registered=app.key_conflicts=0;
    wd_bindings_free(&app.bindings);
}

HRESULT wd_controls_load(void)
{
    WdBindings fresh={};
    HRESULT hr=wd_bindings(app.db,&fresh);
    if (FAILED(hr)) return hr;
    wd_controls_close();
    app.bindings=fresh;
    app.profile_failed=false;
    if (!app.bindings.count) wd_rule_select(nullptr,0);
    if (!app.headless) {
        for (unsigned i=0;i<app.bindings.key_count;i++) {
            const WdShortcut *k=&app.bindings.keys[i];
            if (RegisterHotKey(app.window,WD_HOTKEY_FIRST+(int)i,k->mods|MOD_NOREPEAT,k->key))
                app.registered|=1u<<i;
            else app.key_conflicts|=1u<<i;
        }
    }
    app.rescan=true;
    return S_OK;
}

static void hint(const WCHAR *message,bool error)
{
    if (app.headless) return;
    NOTIFYICONDATAW data={.cbSize=sizeof(data),.hWnd=app.window,.uID=ID_TRAY,.uFlags=NIF_INFO,
                          .dwInfoFlags=(error ? NIIF_WARNING : NIIF_INFO)|NIIF_NOSOUND};
    wd_copy(data.szInfoTitle,WD_LEN(data.szInfoTitle),WD_ID);
    wd_copy(data.szInfo,WD_LEN(data.szInfo),message);
    Shell_NotifyIconW(NIM_MODIFY,&data);
}

void wd_hotkey(WPARAM id,LPARAM chord)
{
    if (id<WD_HOTKEY_FIRST || id>=WD_HOTKEY_FIRST+app.bindings.key_count ||
        app.locked || app.disconnected || app.sleeping) return;
    unsigned i=(unsigned)(id-WD_HOTKEY_FIRST);
    const WdShortcut *k=&app.bindings.keys[i];
    if (!(app.registered&(1u<<i)) || (LOWORD(chord)&~MOD_NOREPEAT)!=k->mods || HIWORD(chord)!=k->key) return;
    WdCommand c={.op=WD_GLOBAL,.prefs=app.prefs,.topology=app.topology};
    switch (k->action) {
    case WD_KEY_TOGGLE: c.manual=app.manual==WD_AUTO && !app.safe ? WD_PAUSE : WD_AUTO; break;
    case WD_KEY_PAUSE: c.manual=WD_PAUSE; break;
    case WD_KEY_AUTO: c.manual=WD_AUTO; break;
    case WD_KEY_UNLOAD: c.manual=WD_UNLOAD; break;
    case WD_KEY_NEXT: case WD_KEY_PREVIOUS:
        c.op=k->action==WD_KEY_NEXT ? WD_NEXT : WD_PREVIOUS;
        c.index=(int)k->screen;
        break;
    case WD_KEY_MUTE: c.op=WD_PREFS; c.prefs.sound=!c.prefs.sound; break;
    case WD_KEY_QUIETER:
        c.op=WD_PREFS;
        c.prefs.volume=c.prefs.volume>5 ? c.prefs.volume-5 : 0;
        break;
    case WD_KEY_LOUDER:
        c.op=WD_PREFS;
        c.prefs.volume=c.prefs.volume<95 ? c.prefs.volume+5 : 100;
        break;
    case WD_KEY_PROFILE: c.op=WD_PROFILE; c.asset.id=k->profile; break;
    case WD_KEY_LIBRARY: c.op=WD_OPEN; break;
    case WD_KEY_STATUS: c.op=WD_STATUS; break;
    default: return;
    }
    WdStatus state={};
    wd_dispatch(&c,&state);
    if (FAILED(state.result)) hint(wd_error(state.result),true);
    else if (state.deferred) hint(L"Раскладка сохранена и вернётся после смены активного окна.",false);
    else if (c.op==WD_STATUS) {
        WCHAR text[240];
        const WCHAR *mode=state.safe ? L"Безопасный запуск" : state.manual==WD_AUTO ? L"Автоматически" :
                          state.manual==WD_PAUSE ? L"Пауза" : L"Выгружено";
        swprintf(text,WD_LEN(text),L"%ls · Экранов %d · До %d кадров/с\nЗвук %ls · Громкость %u %%%ls",
                 mode,state.count,wd_limit(state.prefs),state.prefs.sound ? L"включён" : L"выключен",
                 state.prefs.volume,state.rule_id ? L"\nДействует правило программы" : L"");
        hint(text,false);
    }
}
