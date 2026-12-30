#include "win_update.h"
#include "ipc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winver.h>

static const WCHAR *const files[]={L"DeskPhoto.exe",L"DeskVideo.exe",L"wdctl.exe",
    L"DeskLibrary.exe",L"LICENSE",L"START.txt",L"WallpaperDesk.exe"};

static DWORD run_tool(const WCHAR *tool,const WCHAR *args)
{
    WCHAR path[WD_PATH],cmd[WD_PATH];
    UINT n=GetSystemDirectoryW(path,WD_LEN(path));
    if (!n || n>=WD_LEN(path) || !wd_join(path,WD_LEN(path),path,tool)) return ERROR_FILE_NOT_FOUND;
    if (GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES && !wcscmp(tool,L"tar.exe")) {
        // The 32-bit process may need the native Windows archive utility.
        n=GetWindowsDirectoryW(path,WD_LEN(path));
        if (!n || n>=WD_LEN(path) || !wd_join(path,WD_LEN(path),path,L"Sysnative\\tar.exe"))
            return ERROR_FILE_NOT_FOUND;
    }
    if (wcslen(path)+wcslen(args)+4>=WD_LEN(cmd)) return ERROR_FILENAME_EXCED_RANGE;
    swprintf(cmd,WD_LEN(cmd),L"\"%ls\" %ls",path,args);
    STARTUPINFOW si={.cb=sizeof(si),.dwFlags=STARTF_USESHOWWINDOW,.wShowWindow=SW_HIDE};
    PROCESS_INFORMATION pi={};
    if (!CreateProcessW(path,cmd,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))
        return GetLastError();
    CloseHandle(pi.hThread);
    DWORD code=ERROR_GEN_FAILURE;
    if (WaitForSingleObject(pi.hProcess,INFINITE)==WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess,&code);
    CloseHandle(pi.hProcess);
    return code;
}

static bool file_version(const WCHAR *file,uint32_t expected)
{
    DWORD size=GetFileVersionInfoSizeW(file,nullptr);
    if (!size || size>1024*1024) return false;
    void *data=malloc(size);
    VS_FIXEDFILEINFO *v=nullptr;
    unsigned n=0;
    bool ok=data && GetFileVersionInfoW(file,0,size,data) &&
        VerQueryValueW(data,L"\\",(void **)&v,&n) && n>=sizeof(*v) && v->dwSignature==VS_FFI_SIGNATURE &&
        HIWORD(v->dwFileVersionMS)==(expected>>24) && LOWORD(v->dwFileVersionMS)==((expected>>16)&255) &&
        HIWORD(v->dwFileVersionLS)==(expected&65535);
    free(data);
    return ok;
}

static bool regular(const WCHAR *path)
{
    DWORD attr=GetFileAttributesW(path);
    return attr!=INVALID_FILE_ATTRIBUTES && !(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
}

static bool backup_name(WCHAR *path,const WCHAR *folder,unsigned i)
{
    WCHAR name[24];
    swprintf(name,WD_LEN(name),L"previous-%u",i);
    return wd_join(path,WD_PATH,folder,name);
}

// Only the seven distributed program files may be replaced. Playlists,
// user's examples, settings and unrelated files in a portable folder survive.
bool wd_portable_update(const WCHAR *dir,const WCHAR *zip,uint64_t token,uint32_t version)
{
    WCHAR folder[WD_PATH],arg[WD_PATH],leaf[64],from[WD_PATH],to[WD_PATH],backup[WD_PATH];
    swprintf(leaf,WD_LEN(leaf),L".WallpaperDesk-%016llx",(unsigned long long)token);
    if (!wd_join(folder,WD_PATH,dir,leaf) || wcslen(folder)+wcslen(zip)+256>=WD_PATH ||
        !CreateDirectoryW(folder,nullptr)) return false;
    swprintf(arg,WD_LEN(arg),L"-xf \"%ls\" -C \"%ls\" DeskPhoto.exe DeskVideo.exe wdctl.exe "
        L"DeskLibrary.exe LICENSE START.txt WallpaperDesk.exe",zip,folder);
    bool ok=run_tool(L"tar.exe",arg)==0;
    unsigned replaced=0;
    for (unsigned i=0;ok && i<WD_LEN(files);i++) {
        ok=wd_join(from,WD_PATH,folder,files[i]) && regular(from) &&
           wd_join(to,WD_PATH,dir,files[i]) && regular(to) &&
           (!wcsstr(files[i],L".exe") || file_version(from,version));
    }
    for (unsigned i=0;ok && i<WD_LEN(files);i++) {
        ok=wd_join(from,WD_PATH,folder,files[i]) && wd_join(to,WD_PATH,dir,files[i]) &&
           backup_name(backup,folder,i) && ReplaceFileW(to,from,backup,0,nullptr,nullptr);
        if (ok) replaced++;
        else if (regular(backup) && !regular(to)) MoveFileExW(backup,to,MOVEFILE_WRITE_THROUGH);
    }
    if (!ok) {
        while (replaced) {
            unsigned i=--replaced;
            if (wd_join(to,WD_PATH,dir,files[i]) && backup_name(backup,folder,i))
                MoveFileExW(backup,to,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
        }
    }
    for (unsigned i=0;i<WD_LEN(files);i++) {
        if (wd_join(from,WD_PATH,folder,files[i])) DeleteFileW(from);
        // Keep any backup that could not be restored on disk.
        if (ok && backup_name(backup,folder,i)) DeleteFileW(backup);
    }
    RemoveDirectoryW(folder);
    return ok;
}

static bool install_msi(const WCHAR *file)
{
    WCHAR args[WD_PATH];
    if (wcslen(file)+48>=WD_LEN(args)) return false;
    swprintf(args,WD_LEN(args),L"/i \"%ls\" /quiet /norestart",file);
    DWORD rc=run_tool(L"msiexec.exe",args);
    return rc==ERROR_SUCCESS || rc==ERROR_SUCCESS_REBOOT_REQUIRED;
}

static bool restart(const WCHAR *file,uint64_t token,bool silent,bool success)
{
    WCHAR cmd[WD_PATH];
    if (wcslen(file)+100>=WD_LEN(cmd)) return false;
    swprintf(cmd,WD_LEN(cmd),L"\"%ls\" %ls %016llx%ls",file,success ? L"--updated" : L"--update-failed",
             (unsigned long long)token,silent ? L" --tray" : L"");
    STARTUPINFOW si={.cb=sizeof(si)};
    PROCESS_INFORMATION pi={};
    if (!CreateProcessW(file,cmd,nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

WdUpgradeState wd_install(WdUpgrade *job)
{
    if (GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)) return WD_UP_FAILED;
    WdPackage package;
    uint32_t version;
    if (!wd_upgrade_catalog(job,&package) || !wd_version_number(package.version,&version))
        return WD_UP_UNTRUSTED;
    WCHAR file[WD_PATH],program[WD_PATH],folder[WD_PATH],setup[WD_PATH];
    if (!wd_upgrade_directory(job->token) || !wd_upgrade_path(setup,job->token,L"setup.exe") ||
        !GetModuleFileNameW(nullptr,program,WD_PATH) || _wcsicmp(program,setup) ||
        !wd_upgrade_path(file,job->token,job->view.portable ? L"package.zip" : L"package.msi") ||
        !regular(file)) return WD_UP_DISK;
    WdStatus state={};
    if (FAILED(wd_call((WdCommand){.op=WD_STATUS},&state)) || state.pid!=job->owner ||
        state.update.state!=WD_UP_INSTALLING || state.update.size!=job->view.size ||
        (job->silent && state.prefs.updates!=WD_UPDATE_AUTO)) return WD_UP_FAILED;
    HANDLE parent=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,job->owner);
    if (!parent) return WD_UP_FAILED;
    WdUpgradeState result=WD_UP_FAILED;
    DWORD length=WD_PATH;
    HANDLE payload=INVALID_HANDLE_VALUE;
    if (!QueryFullProcessImageNameW(parent,0,program,&length) ||
        wd_portable(program)!=job->view.portable || !wd_copy(folder,WD_PATH,program)) goto done;
    WCHAR *leaf=wcsrchr(folder,L'\\');
    if (!leaf || _wcsicmp(leaf+1,WD_ID L".exe")) goto done;
    *leaf=0;
    // Keep an open read-only handle denying write and delete through install.
    payload=CreateFileW(file,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if (payload==INVALID_HANDLE_VALUE || !wd_verify_file(payload,&package)) {
        result=WD_UP_UNTRUSTED;
        goto done;
    }
    if (FAILED(wd_call((WdCommand){.op=WD_QUIT},nullptr)) ||
        WaitForSingleObject(parent,15000)!=WAIT_OBJECT_0) goto done;
    bool ok=job->view.portable ? wd_portable_update(folder,file,job->token,version) : install_msi(file);
    ok=ok && file_version(program,version);
    CloseHandle(payload);
    payload=INVALID_HANDLE_VALUE;
    DeleteFileW(file);
    if (!restart(program,job->token,job->silent,ok))
        MessageBoxW(nullptr,L"Не удалось перезапустить WallpaperDesk. Откройте программу вручную.",
                    WD_ID,MB_OK|MB_ICONWARNING);
    result=ok ? WD_UP_DONE : WD_UP_FAILED;
done:
    if (payload!=INVALID_HANDLE_VALUE) CloseHandle(payload);
    CloseHandle(parent);
    return result;
}

int wd_upgrade_worker(const WCHAR *arg)
{
    WCHAR *end;
    unsigned long long value=wcstoull(arg,&end,10);
    if (!value || value>UINTPTR_MAX || *end) return WD_UP_FAILED;
    HANDLE map=(HANDLE)(uintptr_t)value;
    WdUpgrade *shared=MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(*shared));
    if (!shared) return WD_UP_FAILED;
    WdUpgrade job=*shared;
    WdUpgradeState result=WD_UP_FAILED;
    if (job.magic==WD_UPGRADE_MAGIC && job.owner && job.length<=WD_MANIFEST_LIMIT) {
        result=job.view.state==WD_UP_INSTALLING ? wd_install(&job) : wd_receive(&job);
        *shared=job;
    }
    UnmapViewOfFile(shared);
    CloseHandle(map);
    return result;
}
