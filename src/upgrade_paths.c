#include "win_update.h"
#include <stdio.h>

bool wd_portable(const WCHAR *program)
{
    WCHAR dir[WD_PATH],path[WD_PATH];
    DWORD size=sizeof(dir);
    return RegGetValueW(HKEY_CURRENT_USER,L"Software\\KodKalcor\\WallpaperDesk",L"InstallDir",
                        RRF_RT_REG_SZ,nullptr,dir,&size)!=ERROR_SUCCESS ||
           !wd_join(path,WD_PATH,dir,WD_ID L".exe") || _wcsicmp(program,path)!=0;
}

bool wd_upgrade_path(WCHAR *path,uint64_t token,const WCHAR *leaf)
{
    WCHAR dir[64];
    if (!token || swprintf(dir,WD_LEN(dir),L"update-%016llx",(unsigned long long)token)<0 ||
        !wd_data(path,dir)) return false;
    return !leaf || wd_join(path,WD_PATH,path,leaf);
}

bool wd_upgrade_directory(uint64_t token)
{
    WCHAR path[WD_PATH];
    if (!wd_upgrade_path(path,token,nullptr)) return false;
    DWORD attr=GetFileAttributesW(path);
    return attr!=INVALID_FILE_ATTRIBUTES && (attr&FILE_ATTRIBUTE_DIRECTORY) &&
           !(attr&FILE_ATTRIBUTE_REPARSE_POINT);
}

void wd_upgrade_clean(uint64_t token)
{
    if (!wd_upgrade_directory(token)) return;
    WCHAR path[WD_PATH];
    const WCHAR *known[]={L"package.msi",L"package.zip",L"setup.exe"};
    for (size_t i=0;i<WD_LEN(known);i++) {
        if (wd_upgrade_path(path,token,known[i])) DeleteFileW(path);
    }
    if (wd_upgrade_path(path,token,nullptr)) RemoveDirectoryW(path);
}
