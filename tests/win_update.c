#include "win_update.h"
#include <stdio.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"win_update:%d %s (error %lu)\n", \
    __LINE__,#test,GetLastError()); return 1; } } while (0)

static HANDLE open_file(const WCHAR *path)
{
    return CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
}

int wmain(int argc,WCHAR **argv)
{
    wd_initialize();
    unsigned char data[WD_MANIFEST_LIMIT+1];
    CHECK(wd_trusted_url(WD_WIDEN(WD_MANIFEST_URL)));
    CHECK(!wd_trusted_url(L"http://github.com/KodKalcor/WallpaperDesk/releases/"));
    CHECK(!wd_trusted_url(L"https://github.com.evil.example/KodKalcor/WallpaperDesk/releases/"));
    CHECK(!wd_trusted_url(L"https://github.com/other/WallpaperDesk/releases/"));
    CHECK(!wd_trusted_url(L"https://release-assets.githubusercontent.com/github-production-release-asset/1/asset"));
    CHECK(!wd_trusted_url(L"https://github.com/KodKalcor/WallpaperDesk/releases/../../other"));
    CHECK(!wd_trusted_url(L"https://github.com/KodKalcor/WallpaperDesk/releases/\n"));
    unsigned char fake[WD_SIGNATURE_BYTES]={};
    CHECK(!wd_verify_catalog((const unsigned char *)"test",4,fake));
    if (argc==3 && !wcscmp(argv[1],L"--portable")) {
        WCHAR dir[WD_PATH];
        uint32_t version;
        CHECK(GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)>1 && wd_data(dir,L"portable"));
        CHECK(wd_version_number(WD_VERSION,&version));
        if (!wd_portable_update(dir,argv[2],GetTickCount64(),version)) {
            fprintf(stderr,"ZIP update did not complete (%lu)\n",GetLastError());
            return 2;
        }
        puts("Portable update applied to the test folder");
        return 0;
    }
    if (argc==2 && !wcscmp(argv[1],L"--network")) {
        DWORD n=WD_MANIFEST_LIMIT;
        const WCHAR *url=WD_WIDEN(WD_RELEASES_URL) L"latest/download/SHA256SUMS.txt";
        CHECK(wd_fetch_update(url,data,&n,INVALID_HANDLE_VALUE)==WD_UP_READY);
        data[n]=0;
        CHECK(n>128 && strstr((const char *)data,"  WallpaperDesk-"));
        printf("HTTPS, allowlisted redirects, %lu bytes OK\n",n);
        return 0;
    }
    if (argc==2 && !wcscmp(argv[1],L"--latest")) {
        WdUpgrade job={.view={.state=WD_UP_CHECKING,.portable=true}};
        WdUpgradeState result=wd_receive(&job);
        CHECK(result==WD_UP_CURRENT || result==WD_UP_OFFER);
        printf("Signed latest release %s, Windows " WD_ARCH " ZIP %u bytes OK\n",job.view.version,job.view.size);
        return 0;
    }
    if (argc==1) {
        puts("Transport policy and rejection of an invalid signature OK");
        return 0;
    }
    CHECK(argc==3);
    HANDLE in=open_file(argv[1]);
    DWORD size=0;
    CHECK(in!=INVALID_HANDLE_VALUE && ReadFile(in,data,sizeof(data),&size,nullptr) && CloseHandle(in));
    WdPackage item;
    const char target[]="windows-" WD_ARCH ".msi";
    CHECK(wd_update_parse(data,size,target,"0.0.0",wd_verify_catalog,&item)==WD_UPDATE_AVAILABLE);
    HANDLE file=open_file(argv[2]);
    CHECK(file!=INVALID_HANDLE_VALUE && wd_verify_file(file,&item));
    item.size++;
    CHECK(!wd_verify_file(file,&item));
    item.size--;
    item.sha256[14]^=1;
    CHECK(!wd_verify_file(file,&item) && CloseHandle(file));
    data[34]^=1;
    CHECK(wd_update_parse(data,size,target,"0.0.0",wd_verify_catalog,&item)==WD_UPDATE_UNTRUSTED);
    puts("Signed catalog, size, SHA-256 and rejection of changed data OK");
    return 0;
}
