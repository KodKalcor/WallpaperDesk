#pragma once
#include "core.h"

#define WD_RELEASES_URL "https://github.com/KodKalcor/WallpaperDesk/releases/"
#define WD_MANIFEST_URL WD_RELEASES_URL "latest/download/WallpaperDesk.files"
enum { WD_MANIFEST_LIMIT=8192, WD_PUBLIC_BYTES=422, WD_SIGNATURE_BYTES=384, WD_DIGEST_BYTES=32,
       WD_PACKAGE_MAX=512*1024*1024, WD_CHECK_INTERVAL=6*60*60, WD_VERSION_TEXT=24 };

typedef struct {
    char version[WD_VERSION_TEXT];
    char name[96];
    unsigned size;
    unsigned char sha256[WD_DIGEST_BYTES];
} WdPackage;

typedef bool (*WdVerifySignature)(const unsigned char *data,size_t size,
                                  const unsigned char signature[WD_SIGNATURE_BYTES]);
typedef enum {
    WD_UPDATE_INVALID, WD_UPDATE_UNTRUSTED, WD_UPDATE_MISSING, WD_UPDATE_CURRENT,
    WD_UPDATE_AVAILABLE
} WdUpdateResult;

bool wd_update_key(unsigned char der[WD_PUBLIC_BYTES]);
bool wd_version_number(const char *text,uint32_t *number);
WdUpdateResult wd_update_parse(const unsigned char *bytes,size_t size,const char *suffix,
                               const char *installed,WdVerifySignature verify,WdPackage *package);
bool wd_package_url(const WdPackage *package,char *url,size_t capacity);
