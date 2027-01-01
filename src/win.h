#pragma once
#include "core.h"
#include <windows.h>
#include <objbase.h>
#include <wchar.h>

#define WD_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define WD_MS_100NS 10000LL
#define WD_SECOND 10000000LL
#define WD_ID L"WallpaperDesk"
#if defined(__aarch64__) || defined(_M_ARM64)
#define WD_ARCH "arm64"
#elif defined(__arm__) || defined(_M_ARM)
#define WD_ARCH "arm"
#elif defined(_WIN64)
#define WD_ARCH "x64"
#else
#define WD_ARCH "x86"
#endif
#define WD_PRODUCT WD_ID L" " WD_WIDEN(WD_VERSION)
#define WD_WIDE_IMPL(s) L##s
#define WD_WIDEN(s) WD_WIDE_IMPL(s)

typedef enum { WD_CODEC_UNKNOWN, WD_H264, WD_HEVC, WD_VP9, WD_AV1, WD_CODEC_COUNT } WdCodec;

typedef struct {
    uint64_t volume;
    uint8_t id[16];
    uint64_t bytes, modified;
} WdStamp;

typedef struct {
    int64_t id;
    WdStamp stamp;
    WdKind kind;
    int width, height, fps1000;
    int64_t duration;
    WCHAR path[WD_PATH];
} WdSource;

typedef struct {
    WCHAR key[WD_DISPLAY], label[128];
    WdRect bounds, work;
    HMONITOR monitor;
    bool primary;
} WdOutput;

void wd_initialize(void);
int64_t wd_clock(void);
// All controller deadlines and hidden intervals use the same QPC epoch.
// Mixing a coarse tick count with video time accumulates rounding errors.
static inline uint64_t wd_clock_ms(void)
{
    return (uint64_t)(wd_clock()/WD_MS_100NS);
}
bool wd_copy(WCHAR *dst, size_t cap, const WCHAR *src);
bool wd_join(WCHAR *out, size_t cap, const WCHAR *dir, const WCHAR *name);
bool wd_sibling(WCHAR *path, const WCHAR *name);
bool wd_data(WCHAR *path, const WCHAR *name);
bool wd_instance(WCHAR *dst, size_t cap, const WCHAR *prefix, const WCHAR *suffix);
const WCHAR *wd_basename(const WCHAR *path);
#define WD_PHOTO_PATTERNS L"*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.tif;*.tiff;*.heic;*.heif;*.avif"
#define WD_VIDEO_PATTERNS L"*.mp4;*.m4v;*.mov;*.webm;*.mkv"
const WCHAR *wd_file_label(const WCHAR *path);
bool wd_file_kind(const WCHAR *path, WdKind *out);
HANDLE wd_open_source(const WCHAR *path, WdStamp *out, WCHAR *normal);
HANDLE wd_try_source(const WCHAR *path, WdStamp *out, WCHAR *normal, bool *busy);
HANDLE wd_hold_source(const WdSource *src,bool *busy);
bool wd_changed(const WdSource *src);
int wd_outputs(WdOutput *out);
WdRect wd_rect(RECT rect);
RECT wd_native(WdRect rect);
const WCHAR *wd_reason(WdReason reason);
const WCHAR *wd_error(HRESULT hr);

#define WD_E_STALE     ((HRESULT)0x80040220L)
#define WD_E_LIST_NAME ((HRESULT)0x80040221L)
#define WD_E_LIST      ((HRESULT)0x80040222L)
#define WD_E_MOVED     ((HRESULT)0x80040201L)
#define WD_E_FORMAT    ((HRESULT)0x80040202L)
#define WD_E_VIDEO     ((HRESULT)0x80040203L)
#define WD_E_DECODER   ((HRESULT)0x80040204L)
#define WD_E_DESKTOP   ((HRESULT)0x80040205L)
#define WD_E_STORE     ((HRESULT)0x80040206L)
#define WD_E_ACTIVE    ((HRESULT)0x80040207L)
#define WD_E_TIMEOUT   ((HRESULT)0x80040208L)
#define WD_E_OFFLINE   ((HRESULT)0x80040209L)
#define WD_E_CRASH     ((HRESULT)0x8004020AL)
#define WD_E_DUPLICATE ((HRESULT)0x8004020BL)
#define WD_E_TOO_BIG   ((HRESULT)0x8004020CL)
#define WD_E_DISPLAY   ((HRESULT)0x8004020DL)
#define WD_E_MEDIA     ((HRESULT)0x8004020EL)
#define WD_E_BUSY      ((HRESULT)0x8004020FL)
#define WD_E_REJECT    ((HRESULT)0x80040210L)
#define WD_E_BACKUP    ((HRESULT)0x80040211L)
#define WD_E_NEWER_DB  ((HRESULT)0x80040212L)
#define WD_E_MIGRATION ((HRESULT)0x80040213L)
