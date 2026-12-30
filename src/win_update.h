#pragma once
#include "win.h"
#include "update.h"

typedef enum {
    WD_UP_IDLE, WD_UP_CHECKING, WD_UP_CURRENT, WD_UP_OFFER, WD_UP_LOADING,
    WD_UP_READY, WD_UP_INSTALLING, WD_UP_NETWORK, WD_UP_UNTRUSTED, WD_UP_DISK,
    WD_UP_MISSING, WD_UP_FAILED, WD_UP_DONE, WD_UP_COUNT
} WdUpgradeState;

typedef struct {
    WdUpgradeState state;
    bool portable;
    unsigned size;
    char version[WD_VERSION_TEXT];
    uint64_t checked;
} WdUpgradeView;

enum { WD_UPGRADE_MAGIC=0x57445501 };
typedef struct {
    DWORD magic,owner;
    WdUpgradeView view;
    uint64_t token;
    DWORD length;
    bool silent;
    unsigned char catalog[WD_MANIFEST_LIMIT];
} WdUpgrade;

bool wd_verify_catalog(const unsigned char *data,size_t size,const unsigned char *signature);
bool wd_verify_file(HANDLE file,const WdPackage *package);
bool wd_trusted_url(const WCHAR *url);
WdUpgradeState wd_fetch_update(const WCHAR *url,unsigned char *data,DWORD *length,HANDLE file);
bool wd_portable(const WCHAR *program);
bool wd_upgrade_path(WCHAR *path,uint64_t token,const WCHAR *leaf);
bool wd_upgrade_directory(uint64_t token);
void wd_upgrade_clean(uint64_t token);
bool wd_upgrade_catalog(WdUpgrade *job,WdPackage *package);
WdUpgradeState wd_receive(WdUpgrade *job);
bool wd_portable_update(const WCHAR *dir,const WCHAR *zip,uint64_t token,uint32_t version);
WdUpgradeState wd_install(WdUpgrade *job);
int wd_upgrade_worker(const WCHAR *arg);
