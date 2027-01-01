#include "win.h"
#include <shlobj.h>
#include <mferror.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static int64_t frequency;
static LUID authentication;

void wd_initialize(void)
{
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    frequency = freq.QuadPart;
    HANDLE token;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        TOKEN_STATISTICS info;
        DWORD size;
        if (GetTokenInformation(token, TokenStatistics, &info, sizeof(info), &size))
            authentication = info.AuthenticationId;
        CloseHandle(token);
    }
}

int64_t wd_clock(void)
{
    LARGE_INTEGER n;
    QueryPerformanceCounter(&n);
    return n.QuadPart / frequency * WD_SECOND +
           (n.QuadPart % frequency) * WD_SECOND / frequency;
}

bool wd_copy(WCHAR *dst, size_t cap, const WCHAR *src)
{
    if (!cap || !src || wcsnlen(src, cap) >= cap) return false;
    memmove(dst, src, (wcslen(src) + 1) * sizeof(*dst));
    return true;
}

bool wd_join(WCHAR *out, size_t cap, const WCHAR *dir, const WCHAR *name)
{
    size_t n = wcslen(dir), m = wcslen(name);
    if (!n || n + m + 2 > cap) return false;
    memmove(out, dir, n * sizeof(*out));
    if (out[n-1] != L'\\') out[n++] = L'\\';
    memcpy(out+n, name, (m+1)*sizeof(*out));
    return true;
}

bool wd_sibling(WCHAR *path, const WCHAR *name)
{
    DWORD n = GetModuleFileNameW(nullptr, path, WD_PATH);
    WCHAR *base;
    if (!n || n >= WD_PATH || !(base = wcsrchr(path, L'\\'))) return false;
    return wd_copy(base + 1, WD_PATH - (size_t)(base + 1 - path), name);
}

bool wd_data(WCHAR *path, const WCHAR *name)
{
    PWSTR local = nullptr;
    WCHAR *dir = calloc(WD_PATH, sizeof(WCHAR));
    bool ok = false;
    if (!dir) return false;
    DWORD size = GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR", dir, WD_PATH);
    if (size >= WD_PATH) goto done;
    if (!size) {
        if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_CREATE,
                                        nullptr, &local))) goto done;
        if (!wd_join(dir, WD_PATH, local, WD_ID)) goto done;
    }
    if (!CreateDirectoryW(dir, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) goto done;
    ok = wd_join(path, WD_PATH, dir, name);
done:
    CoTaskMemFree(local);
    free(dir);
    return ok;
}

bool wd_instance(WCHAR *dst, size_t cap, const WCHAR *prefix, const WCHAR *suffix)
{
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return false;
    WCHAR mode[32]={};
    DWORD size=GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0);
    if (size) {
        if (size>WD_PATH) return false;
        WCHAR *dir=calloc(size,sizeof(WCHAR));
        if (!dir) return false;
        if (GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",dir,size)!=size-1) {
            free(dir);
            return false;
        }
        // Each test profile needs an independent mutex and named pipe, including
        // when testing multiple architectures in the same interactive session.
        uint64_t tag=14695981039346656037ULL;
        for (const WCHAR *p=dir;*p;p++) tag=(tag^*p)*1099511628211ULL;
        swprintf(mode,WD_LEN(mode),L".Test.%016llx",(unsigned long long)tag);
        free(dir);
    }
    int n = swprintf(dst, cap, L"%lsWallpaperDesk.v1.%lx.%lx.%lx%ls.%ls", prefix, session,
                     (DWORD)authentication.HighPart, authentication.LowPart, mode, suffix);
    return n > 0 && (size_t)n < cap;
}

const WCHAR *wd_basename(const WCHAR *path)
{
    const WCHAR *name = wcsrchr(path, L'\\');
    return name ? name + 1 : path;
}

typedef struct { const WCHAR *ext,*label; WdKind kind; } MediaType;
static const MediaType *media_type(const WCHAR *path)
{
    static const MediaType types[]={
        {L".mp4",L"MP4",WD_VIDEO},{L".m4v",L"M4V",WD_VIDEO},
        {L".mov",L"MOV",WD_VIDEO},{L".webm",L"WebM",WD_VIDEO},
        {L".mkv",L"MKV",WD_VIDEO},
        {L".png",L"PNG",WD_PHOTO},{L".jpg",L"JPEG",WD_PHOTO},{L".jpeg",L"JPEG",WD_PHOTO},
        {L".bmp",L"BMP",WD_PHOTO},{L".webp",L"WebP",WD_PHOTO},
        {L".tif",L"TIFF",WD_PHOTO},{L".tiff",L"TIFF",WD_PHOTO},
        {L".heic",L"HEIC",WD_PHOTO},{L".heif",L"HEIF",WD_PHOTO},{L".avif",L"AVIF",WD_PHOTO}
    };
    const WCHAR *ext=wcsrchr(wd_basename(path),L'.');
    if (ext) for (unsigned i=0;i<WD_LEN(types);i++)
        if (!_wcsicmp(ext,types[i].ext)) return &types[i];
    return nullptr;
}

const WCHAR *wd_file_label(const WCHAR *path)
{
    const MediaType *type=media_type(path);
    return type ? type->label : L"";
}

bool wd_file_kind(const WCHAR *path, WdKind *out)
{
    const MediaType *type=media_type(path);
    if (!type) return false;
    *out=type->kind;
    return true;
}

static bool drive_file(const WCHAR *path)
{
    WCHAR letter = path[0];
    if (!((letter >= L'a' && letter <= L'z') || (letter >= L'A' && letter <= L'Z')) ||
        path[1] != L':' || path[2] != L'\\' || !path[3] || wcspbrk(path+3, L":*?\"<>|/"))
        return false;
    WCHAR drive[] = {letter,L':',L'\\',0};
    return GetDriveTypeW(drive) == DRIVE_FIXED;
}

// Use the final path and file ID from the same open handle used by the decoder.
HANDLE wd_open_source(const WCHAR *path, WdStamp *out, WCHAR *normal)
{
    return wd_try_source(path,out,normal,nullptr);
}

static HANDLE open_source(const WCHAR *path,WdStamp *out,WCHAR *normal,bool *busy,DWORD sharing)
{
    if (busy) *busy=false;
    if (!path || !out) return INVALID_HANDLE_VALUE;
    if (!wcsncmp(path, L"\\\\?\\", 4)) path += 4;
    if (!drive_file(path) || wcslen(path) + 5 > WD_PATH) return INVALID_HANDLE_VALUE;
    WCHAR *full = malloc(WD_PATH*sizeof(WCHAR));
    if (!full) return INVALID_HANDLE_VALUE;
    wcscpy(full,L"\\\\?\\");
    wcscpy(full+4,path);
    HANDLE file = CreateFileW(full, GENERIC_READ, sharing, nullptr,
                              OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file==INVALID_HANDLE_VALUE && busy) {
        DWORD error=GetLastError();
        *busy=error==ERROR_SHARING_VIOLATION || error==ERROR_LOCK_VIOLATION;
    }
    if (file != INVALID_HANDLE_VALUE) {
        FILE_ID_INFO id;
        BY_HANDLE_FILE_INFORMATION info;
        DWORD n = GetFinalPathNameByHandleW(file, full, WD_PATH, FILE_NAME_NORMALIZED);
        if (!n || n>=WD_PATH || wcsncmp(full,L"\\\\?\\",4) || !drive_file(full+4) ||
            GetFileType(file)!=FILE_TYPE_DISK || !GetFileInformationByHandle(file,&info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
                                      FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DEVICE)) ||
            !GetFileInformationByHandleEx(file,FileIdInfo,&id,sizeof(id))) {
            CloseHandle(file);
            file = INVALID_HANDLE_VALUE;
        } else {
            *out = (WdStamp){
                .volume = id.VolumeSerialNumber,
                .bytes = ((uint64_t)info.nFileSizeHigh<<32) | info.nFileSizeLow,
                .modified = ((uint64_t)info.ftLastWriteTime.dwHighDateTime<<32) |
                             info.ftLastWriteTime.dwLowDateTime
            };
            memcpy(out->id,id.FileId.Identifier,sizeof(out->id));
            if (normal) wcscpy(normal,full+4);
        }
    }
    free(full);
    return file;
}

HANDLE wd_try_source(const WCHAR *path,WdStamp *out,WCHAR *normal,bool *busy)
{
    return open_source(path,out,normal,busy,FILE_SHARE_READ|FILE_SHARE_DELETE);
}

// Keep the verified original readable and at this path until the editor
// commits the step. Ordinary playback continues to allow file renames.
HANDLE wd_hold_source(const WdSource *src,bool *busy)
{
    WdStamp stamp;
    HANDLE file=open_source(src->path,&stamp,nullptr,busy,FILE_SHARE_READ);
    if (file!=INVALID_HANDLE_VALUE && memcmp(&stamp,&src->stamp,sizeof(stamp))) {
        CloseHandle(file);
        return INVALID_HANDLE_VALUE;
    }
    return file;
}

bool wd_changed(const WdSource *src)
{
    WdStamp stamp;
    HANDLE file = wd_open_source(src->path, &stamp, nullptr);
    if (file == INVALID_HANDLE_VALUE) return true;
    CloseHandle(file);
    return memcmp(&stamp, &src->stamp, sizeof(stamp)) != 0;
}

WdRect wd_rect(RECT r)
{
    return (WdRect){r.left,r.top,r.right-r.left,r.bottom-r.top};
}
RECT wd_native(WdRect r)
{
    return (RECT){r.x,r.y,r.x+r.w,r.y+r.h};
}

typedef struct { WdOutput *list; int count; } Outputs;
static BOOL CALLBACK add_monitor(HMONITOR mon, HDC dc, LPRECT rect, LPARAM param)
{
    (void)dc;
    (void)rect;
    Outputs *outputs = (Outputs *)param;
    MONITORINFOEXW info = {.cbSize=sizeof(info)};
    if (!GetMonitorInfoW(mon,(MONITORINFO *)&info)) return TRUE;
    bool primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    if (outputs->count < WD_MAX_OUTPUTS || primary) {
        DISPLAY_DEVICEW dev = {.cb=sizeof(dev)};
        WdOutput tmp = {.monitor=mon, .primary=primary, .bounds=wd_rect(info.rcMonitor),
                        .work=wd_rect(info.rcWork)};
        if (EnumDisplayDevicesW(info.szDevice,0,&dev,EDD_GET_DEVICE_INTERFACE_NAME))
            wd_copy(tmp.key, WD_LEN(tmp.key), dev.DeviceID);
        wd_copy(tmp.label, WD_LEN(tmp.label), dev.DeviceString[0] ? dev.DeviceString : info.szDevice);
        int i = outputs->count < WD_MAX_OUTPUTS ? outputs->count : WD_MAX_OUTPUTS - 1;
        if (primary && i) {
            memmove(&outputs->list[1], &outputs->list[0], sizeof(tmp)*i);
            i=0;
        }
        outputs->list[i]=tmp;
    }
    outputs->count++;
    return TRUE;
}

int wd_outputs(WdOutput *out)
{
    // The isolated test profile can exercise topology changes without changing
    // system settings or relying on a particular set of physical monitors.
    WCHAR count[4];
    if (GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0) &&
        GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_OUTPUTS",count,WD_LEN(count))==1 &&
        count[0]>=L'1' && count[0]<=L'0'+WD_MAX_OUTPUTS) {
        int n=count[0]-L'0';
        for (int i=0;i<n;i++) {
            WdRect r=i==1 ? (WdRect){-640,0,640,360} : i==2 ? (WdRect){640,-140,360,640} :
                    (WdRect){i ? 1000+(i-3)*640 : 0,0,640,360};
            if (n==1) r=(WdRect){0,0,1920,1080};
            out[i]=(WdOutput){.bounds=r,.work=r,.primary=i==0};
            swprintf(out[i].key,WD_DISPLAY,L"Test-%d",i+1);
            swprintf(out[i].label,WD_LEN(out[i].label),L"Test monitor %d",i+1);
        }
        return n;
    }
    Outputs list = {out,0};
    EnumDisplayMonitors(nullptr,nullptr,add_monitor,(LPARAM)&list);
    int n = list.count < WD_MAX_OUTPUTS ? list.count : WD_MAX_OUTPUTS;
    bool duplicate[WD_MAX_OUTPUTS] = {};
    for (int i=0;i<n;i++) for (int j=i+1;j<n;j++)
        if (!_wcsicmp(out[i].key,out[j].key)) duplicate[i]=duplicate[j]=true;
    for (int i=0;i<n;i++) if (duplicate[i]) out[i].key[0]=0;
    return list.count;
}

const WCHAR *wd_reason(WdReason r)
{
    static const WCHAR *labels[] = {
        L"Работает", L"Фон Windows", L"Нет подключения", L"Сеанс неактивен",
        L"Выгружено", L"Игра на полном экране", L"Пауза", L"Экономия заряда",
        L"Экран перекрыт", L"Ошибка", L"Подготовка…", L"Правило программы"
    };
    return (unsigned)r < WD_LEN(labels) ? labels[r] : L"Неизвестно";
}

const WCHAR *wd_error(HRESULT hr)
{
    switch (hr) {
    case S_OK: return L"Готово";
    case WD_E_MOVED: return L"Файл изменён или недоступен. Укажите его заново.";
    case WD_E_FORMAT: return L"Выберите локальное фото с одним кадром или видео поддерживаемого формата.";
    case WINCODEC_ERR_COMPONENTNOTFOUND: return L"Windows не нашла декодер изображения. Проверьте расширения для фотографий.";
    case WINCODEC_ERR_UNKNOWNIMAGEFORMAT:
    case WINCODEC_ERR_BADIMAGE:
    case WINCODEC_ERR_BADHEADER: return L"Не удалось прочитать изображение. Проверьте формат и целостность файла.";
    case WD_E_TOO_BIG: return L"Размер файла или разрешение превышает допустимый предел.";
    case MF_E_TOPO_CODEC_NOT_FOUND: return L"В Windows нет нужного декодера. Проверьте расширения мультимедиа.";
    case MF_E_UNSUPPORTED_BYTESTREAM_TYPE:
    case MF_E_UNSUPPORTED_FORMAT:
    case MF_E_INVALIDMEDIATYPE:
    case WD_E_VIDEO: return L"Нужно 8-битное SDR-видео H.264, HEVC, VP9 или AV1 с квадратными пикселями.";
    case MF_E_UNSUPPORTED_D3D_TYPE:
    case WD_E_DECODER: return L"Для этого видео недоступно аппаратное декодирование Direct3D 11.";
    case WD_E_DESKTOP: return L"Не найден подходящий слой рабочего стола Windows.";
    case WD_E_DISPLAY: return L"Не удалось определить монитор. Проверьте подключение.";
    case WD_E_STORE: return L"Не удалось сохранить данные библиотеки.";
    case WD_E_BACKUP: return L"Не удалось создать или проверить резервную копию библиотеки. "
        L"Обновление остановлено. Проверьте свободное место и доступ к папке WallpaperDesk в LocalAppData.";
    case WD_E_NEWER_DB: return L"Библиотека сохранена в более новой версии WallpaperDesk. "
        L"Обновите приложение или восстановите совместимую копию в отдельной папке.";
    case WD_E_MIGRATION: return L"Не удалось обновить библиотеку. Изменения отменены. "
        L"Закройте остальные экземпляры WallpaperDesk и повторите попытку.";
    case WD_E_ACTIVE: return L"Элемент используется. Проверьте обои, плейлисты, раскладки, правила и сочетания клавиш.";
    case WD_E_STALE: return L"Плейлист уже изменён. Откройте его заново.";
    case WD_E_LIST_NAME: return L"Укажите уникальное название плейлиста.";
    case WD_E_LIST: return L"Проверьте список файлов, длительности и время показа.";
    case WD_E_TIMEOUT: return L"Истекло время ожидания. Повторите попытку.";
    case WD_E_OFFLINE: return L"Запустите WallpaperDesk и повторите попытку.";
    case WD_E_CRASH: return L"Проигрыватель остановлен после сбоя.";
    case WD_E_DUPLICATE: return L"Этот файл уже добавлен в библиотеку.";
    case WD_E_MEDIA: return L"Не удалось прочитать кадр. Проверьте файл и компоненты мультимедиа Windows.";
    case WD_E_BUSY: return L"Дождитесь завершения операции.";
    case WD_E_REJECT: return L"Операция недоступна для выбранного объекта.";
    case E_OUTOFMEMORY: return L"Недостаточно памяти.";
    default: return L"Не удалось выполнить операцию.";
    }
}
