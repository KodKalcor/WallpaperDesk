#include "control.h"
#include <stdio.h>
#include <string.h>

// The controller is instantiated in the test. Its real, isolated worker
// always inherits a private test directory, so an install cannot take place.
Controller app;
#define CHECK(test) do { if (!(test)) { fprintf(stderr,"update_flow:%d %s (error %lu)\n", \
    __LINE__,#test,GetLastError()); return 1; } } while (0)

static bool finish(WdUpgradeState expected)
{
    if (!app.updater || WaitForSingleObject(app.updater,60000)!=WAIT_OBJECT_0) return false;
    wd_upgrade_result();
    if (app.upgrade.view.state!=expected)
        fprintf(stderr,"Expected state %d, received %d\n",expected,app.upgrade.view.state);
    return app.upgrade.view.state==expected && !app.updater && !app.cancel_update;
}

static int check_flow(const WCHAR *catalog,bool portable)
{
    WdUpgrade *job=&app.upgrade;
    *job=(WdUpgrade){.owner=GetCurrentProcessId(),.magic=WD_UPGRADE_MAGIC,
        .view={.state=WD_UP_OFFER,.portable=portable,.size=128,.version="1.2.3"}};
    // The default offline test rejects corrupt metadata before any HTTP.
    // The optional fixture is a signed release newer than the test build.
    if (catalog) {
        HANDLE file=CreateFileW(catalog,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL,nullptr);
        CHECK(file!=INVALID_HANDLE_VALUE);
        CHECK(ReadFile(file,job->catalog,sizeof(job->catalog),&job->length,nullptr) && CloseHandle(file));
        WdPackage item;
        const char *suffix=portable ? "windows-" WD_ARCH ".zip" : "windows-" WD_ARCH ".msi";
        CHECK(wd_update_parse(job->catalog,job->length,suffix,WD_VERSION,wd_verify_catalog,&item)==WD_UPDATE_AVAILABLE);
        job->view.size=item.size;
        memcpy(job->view.version,item.version,sizeof(item.version));
    }
    app.prefs.updates=WD_UPDATE_ASK;
    wd_upgrade_schedule();
    CHECK(app.check_at>GetTickCount64());
    wd_upgrade_tick();
    CHECK(!app.updater && !job->token && job->view.state==WD_UP_OFFER);
    CHECK(FAILED(wd_upgrade_command(WD_INSTALL_UPDATE,true)));
    CHECK(SUCCEEDED(wd_upgrade_command(WD_DOWNLOAD_UPDATE,true)));
    CHECK(FAILED(wd_upgrade_command(WD_DOWNLOAD_UPDATE,true)));
    CHECK(FAILED(wd_upgrade_command(WD_INSTALL_UPDATE,true)));
    uint64_t token=job->token;
    CHECK(token && job->view.state==WD_UP_LOADING);
    if (catalog) {
        CHECK(finish(WD_UP_READY));
        WCHAR path[WD_PATH];
        CHECK(wd_upgrade_path(path,token,portable ? L"package.zip" : L"package.msi"));
        WIN32_FILE_ATTRIBUTE_DATA attrs;
        CHECK(GetFileAttributesExW(path,GetFileExInfoStandard,&attrs) &&
              !attrs.nFileSizeHigh && attrs.nFileSizeLow==job->view.size);
        printf("Verified %s %s, %u bytes, waiting for install consent\n",
               job->view.version,portable ? "ZIP" : "MSI",job->view.size);
    } else {
        CHECK(finish(WD_UP_UNTRUSTED) && !wd_upgrade_directory(token));
        job->token=token;
        job->view.state=WD_UP_READY;
        WCHAR folder[WD_PATH];
        CHECK(wd_upgrade_path(folder,token,nullptr) && CreateDirectoryW(folder,nullptr));
    }
    wd_upgrade_tick();
    CHECK(!app.updater && job->view.state==WD_UP_READY && wd_upgrade_directory(token));
    app.prefs.updates=WD_UPDATE_MANUAL;
    wd_upgrade_schedule();
    wd_upgrade_tick();
    CHECK(!app.updater && !app.check_at && job->view.state==WD_UP_READY);
    app.prefs.updates=WD_UPDATE_AUTO;
    app.library=GetCurrentProcess();
    wd_upgrade_tick();
    CHECK(!app.updater && job->view.state==WD_UP_READY);
    app.library=nullptr;
    app.fullscreen=true;
    wd_upgrade_tick();
    CHECK(!app.updater && job->view.state==WD_UP_READY);
    app.fullscreen=false;
    app.prefs.updates=WD_UPDATE_ASK;
    if (portable) {
        CHECK(SUCCEEDED(wd_upgrade_command(WD_LATER_UPDATE,true)) && job->view.state==WD_UP_IDLE);
    } else {
        CHECK(SUCCEEDED(wd_upgrade_command(WD_INSTALL_UPDATE,true)) && job->view.state==WD_UP_INSTALLING);
        CHECK(finish(WD_UP_FAILED)); // test directory interlock
    }
    CHECK(!wd_upgrade_directory(token));
    return 0;
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    CHECK(argc==1 || argc==2);
    WCHAR dir[WD_PATH],name[120];
    swprintf(name,WD_LEN(name),L"update-test-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    CHECK(GetFullPathNameW(L".",WD_PATH,dir,nullptr) && wd_join(dir,WD_PATH,dir,name));
    CHECK(CreateDirectoryW(dir,nullptr) && SetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir));
    app.job=wd_job();
    CHECK(app.job && SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    CHECK(check_flow(argc==2 ? argv[1] : nullptr,true)==0);
    CHECK(check_flow(argc==2 ? argv[1] : nullptr,false)==0);
    app.upgrade.view.state=WD_UP_OFFER;
    CHECK(SUCCEEDED(wd_upgrade_command(WD_DOWNLOAD_UPDATE,true)));
    wd_upgrade_end();
    CHECK(!wd_upgrade_directory(app.upgrade.token));
    CloseHandle(app.job);
    CoUninitialize();
    CHECK(RemoveDirectoryW(dir));
    puts("Separate approvals, manual mode, deferral, cancellation and staging cleanup OK");
    return 0;
}
