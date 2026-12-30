#include "control.h"
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>

// No HTTP or package parsing on the controller's message loop. The short
// lived worker sees one inherited mapping, exits after each approved phase
// and is absent while the user is deciding whether to continue.
static DWORD WINAPI run_task(void *arg)
{
    WdUpgrade *transfer=arg;
    SECURITY_ATTRIBUTES sa={sizeof(sa),nullptr,TRUE};
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,sizeof(*transfer),nullptr);
    if (!mapping) return WD_UP_FAILED;
    WdUpgrade *job=MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(*job));
    DWORD rc=WD_UP_FAILED;
    if (job) {
        *job=*transfer;
        WCHAR args[96],source[WD_PATH],setup[WD_PATH];
        swprintf(args,WD_LEN(args),L"--updater %llu",(unsigned long long)(uintptr_t)mapping);
        HANDLE proc=nullptr;
        if (job->view.state==WD_UP_INSTALLING) {
            // An installer must survive application shutdown and must not
            // keep any of the binaries that it will replace mapped in memory.
            if (wd_upgrade_directory(job->token) && wd_sibling(source,L"DeskLibrary.exe") &&
                wd_upgrade_path(setup,job->token,L"setup.exe") && CopyFileW(source,setup,TRUE))
                wd_spawn_path(setup,args,nullptr,&mapping,1,&proc);
        } else wd_spawn(L"DeskLibrary.exe",args,app.job,&mapping,1,&proc);
        if (proc) {
            HANDLE handles[]={proc,app.cancel_update};
            DWORD outcome=WaitForMultipleObjects(app.cancel_update ? 2 : 1,handles,FALSE,INFINITE);
            if (outcome==WAIT_OBJECT_0+1) {
                // Only a transient network worker is cancellable. The
                // installer explicitly outlives the original controller.
                TerminateProcess(proc,ERROR_CANCELLED);
                WaitForSingleObject(proc,2000);
            }
            if (outcome==WAIT_OBJECT_0 && GetExitCodeProcess(proc,&rc) &&
                rc>WD_UP_IDLE && rc<WD_UP_COUNT && job->magic==WD_UPGRADE_MAGIC &&
                job->owner==GetCurrentProcessId() && job->length<=WD_MANIFEST_LIMIT)
                *transfer=*job;
            else rc=WD_UP_FAILED;
            CloseHandle(proc);
        }
        UnmapViewOfFile(job);
    }
    CloseHandle(mapping);
    return rc;
}

void wd_upgrade_schedule(void)
{
    app.check_at=app.headless || app.prefs.updates==WD_UPDATE_MANUAL ? 0 : GetTickCount64()+20000;
}

static void later(void)
{
    app.check_at=app.headless || app.prefs.updates==WD_UPDATE_MANUAL ? 0 :
        GetTickCount64()+1000ULL*WD_CHECK_INTERVAL;
}

HRESULT wd_upgrade_command(WdOperation op,bool user)
{
    if (app.updater) return WD_E_REJECT;
    WdUpgrade *u=&app.upgrade;
    WdUpgradeState state=u->view.state;
    if (op==WD_LATER_UPDATE || op==WD_CHECK_UPDATES) {
        if (u->token) wd_upgrade_clean(u->token);
        uint64_t checked=u->view.checked;
        *u=(WdUpgrade){.magic=WD_UPGRADE_MAGIC,.owner=GetCurrentProcessId()};
        u->view.checked=checked;
        later();
        if (op==WD_LATER_UPDATE) return S_OK;
        WCHAR exe[WD_PATH];
        if (!wd_sibling(exe,WD_ID L".exe")) return WD_E_STORE;
        u->view.portable=wd_portable(exe);
        u->view.state=WD_UP_CHECKING;
        app.user_check=user;
    } else if (op==WD_DOWNLOAD_UPDATE && state==WD_UP_OFFER) {
        GUID guid;
        if (FAILED(CoCreateGuid(&guid))) return WD_E_STORE;
        memcpy(&u->token,guid.Data4,sizeof(u->token));
        if (!u->token) return WD_E_STORE;
        u->view.state=WD_UP_LOADING;
    } else if (op==WD_INSTALL_UPDATE && state==WD_UP_READY && !app.headless) {
        u->view.state=WD_UP_INSTALLING;
        u->silent=!user;
    } else return WD_E_REJECT;
    if (u->view.state!=WD_UP_INSTALLING &&
        !(app.cancel_update=CreateEventW(nullptr,TRUE,FALSE,nullptr))) {
        u->view.state=WD_UP_FAILED;
        return WD_E_CRASH;
    }
    app.transfer=*u;
    app.updater=CreateThread(nullptr,0,run_task,&app.transfer,0,nullptr);
    if (!app.updater) {
        if (app.cancel_update) CloseHandle(app.cancel_update);
        app.cancel_update=nullptr;
        u->view.state=WD_UP_FAILED;
        return WD_E_CRASH;
    }
    return S_OK;
}

void wd_upgrade_tick(void)
{
    if (app.headless || app.updater || app.ending || app.prefs.updates==WD_UPDATE_MANUAL) return;
    bool wait=app.safe || app.sleeping || app.locked || app.disconnected || app.display_off ||
              app.fullscreen || app.change || app.saver;
    bool due=app.check_at && GetTickCount64()>=app.check_at;
    if (due) later();
    if (wait) {
        if (due) app.check_at=GetTickCount64()+300000;
        return;
    }
    WdUpgradeState state=app.upgrade.view.state;
    if (app.prefs.updates==WD_UPDATE_AUTO && state==WD_UP_OFFER)
        wd_upgrade_command(WD_DOWNLOAD_UPDATE,false);
    else if (app.prefs.updates==WD_UPDATE_AUTO && state==WD_UP_READY) {
        // A foreground edit, import or export must finish before an automatic
        // restart. Explicit install requests have already been confirmed.
        if (!app.library && !app.library_start) wd_upgrade_command(WD_INSTALL_UPDATE,false);
    } else if (due && state!=WD_UP_READY) wd_upgrade_command(WD_CHECK_UPDATES,false);
}

static void offer(void)
{
    NOTIFYICONDATAW notice={.cbSize=sizeof(notice),.hWnd=app.window,.uID=ID_TRAY,
                            .uFlags=NIF_INFO,.dwInfoFlags=NIIF_INFO|NIIF_RESPECT_QUIET_TIME};
    WdUpgradeView *view=&app.upgrade.view;
    swprintf(notice.szInfoTitle,WD_LEN(notice.szInfoTitle),L"Доступна WallpaperDesk %hs",view->version);
    swprintf(notice.szInfo,WD_LEN(notice.szInfo),L"%ls · %.1f МБ. Откройте настройки обновлений, чтобы скачать.",
             view->portable ? L"ZIP" : L"MSI",view->size/1048576.);
    Shell_NotifyIconW(NIM_MODIFY,&notice);
}

void wd_upgrade_result(void)
{
    DWORD result=WD_UP_FAILED;
    GetExitCodeThread(app.updater,&result);
    CloseHandle(app.updater);
    app.updater=nullptr;
    if (app.cancel_update) CloseHandle(app.cancel_update);
    app.cancel_update=nullptr;
    app.upgrade=app.transfer;
    WdUpgradeView *view=&app.upgrade.view;
    if (view->state==WD_UP_CHECKING && (result==WD_UP_OFFER || result==WD_UP_CURRENT)) {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        view->checked=((uint64_t)ft.dwHighDateTime<<32)|ft.dwLowDateTime;
    }
    view->state=result<WD_UP_COUNT ? (WdUpgradeState)result : WD_UP_FAILED;
    if (view->state==WD_UP_OFFER && !app.user_check && app.prefs.updates==WD_UPDATE_ASK &&
        !app.headless && !app.locked && !app.fullscreen) offer();
    if (view->state!=WD_UP_READY && app.upgrade.token) {
        wd_upgrade_clean(app.upgrade.token);
        app.upgrade.token=0;
    }
}

void wd_upgrade_end(void)
{
    if (app.updater && app.cancel_update) {
        SetEvent(app.cancel_update);
        if (WaitForSingleObject(app.updater,2500)==WAIT_OBJECT_0) {
            CloseHandle(app.cancel_update);
            app.cancel_update=nullptr;
        }
    }
    if (app.updater) CloseHandle(app.updater);
    if (app.upgrade.token && app.upgrade.view.state!=WD_UP_INSTALLING) wd_upgrade_clean(app.upgrade.token);
}
