#pragma once
#include "draw.h"
#include "ipc.h"
#include "child.h"
#include <shellapi.h>

enum {
    UI_TASK=WM_APP+12, UI_IMPORTED, UI_PROGRESS, UI_SEARCH=100,
    UI_LIBRARY, UI_PREFS, UI_SCREEN, UI_ADD, UI_SORT, UI_ALL, UI_PHOTOS, UI_VIDEOS,
    UI_FAV_ONLY, UI_ACCESS, UI_FAVORITE, UI_MORE, UI_MODE, UI_MATTE, UI_APPLY, UI_CLEAR,
    UI_PAUSE, UI_MENU, UI_NEXT, UI_INFO, UI_RESUME, UI_PICK, UI_RELINK, UI_DELETE,
    UI_PREVIEW, UI_BACK, UI_RESET, UI_CANCEL, UI_IDENTIFY, UI_COVERED, UI_BATTERY,
    UI_AUTOSTART, UI_REPORT, UI_THEME, UI_EXAMPLES, UI_STOP_IMPORT, UI_ZOOM,
    UI_MINIMIZE, UI_MAXIMIZE, UI_CLOSE, UI_OPEN_FOLDER, UI_CLEAR_SEARCH,
    UI_PRESET=200, UI_FPS=220, UI_TARGET=240, UI_FIT=260, UI_ORDER=280, UI_AVAILABLE=300, UI_GPU=320,
    UI_TILE=1000, UI_STAR=2000000
};

enum { UI_CACHE=48, UI_ACTIONS=256, UI_TOAST=1, UI_IMPORT_TIMER=2, UI_FOCUS=3, UI_NUMBERS=4 };
typedef enum { JOB_STATUS, JOB_COMMAND, JOB_CATALOG, JOB_THUMB, JOB_MISSING,
               JOB_FAVORITE, JOB_DELETE } JobType;

typedef struct Task {
    struct Task *next;
    JobType type;
    WdCommand command;
    WdStatus status;
    WdCatalog catalog;
    WdImage image;
    HRESULT result;
    int64_t id;
    bool enabled;
    unsigned serial;
} Task;

typedef struct {
    HWND owner;
    HANDLE cancel, event, thread, job;
    CRITICAL_SECTION lock;
    Task *first,*last;
    volatile LONG generation;
} Worker;

typedef struct {
    HWND owner;
    HANDLE job, stop, thread;
    WCHAR **paths;
    int count, success, duplicates, failed;
    volatile LONG progress;
    int64_t latest, replace;
    HRESULT error;
} Batch;

typedef struct {
    int64_t id;
    int w,h;
    unsigned last, serial;
    WdTexture *texture;
} Poster;
typedef struct { int id; WdRect bounds; WCHAR name[128]; } Action;
typedef struct {
    unsigned paper, panel, ink, muted, faint, line, soft, hover, blue, tint, ok, danger, on_blue;
    bool dark, contrast;
} Palette;
typedef struct {
    HWND window,edit,buttons[UI_ACTIONS], preview;
    WdChild player;
    WdSource *preview_source;
    HWND numbers[WD_MAX_OUTPUTS];
    HFONT edit_font;
    HBRUSH edit_brush;
    HICON icon;
    WdCanvas *draw;
    WdStatus status;
    WdCatalog library;
    Worker worker;
    Batch *batch;
    WdItem **visible;
    Poster cache[UI_CACHE];
    int count, index, active, width, height, dpi, order, access, kind;
    int scroll, maximum, columns, row_height, hot, down, focus, pending_focus;
    int settings_scroll, settings_max;
    int64_t selected, after_load;
    unsigned serial, use, request;
    Action actions[UI_ACTIONS];
    int action_count;
    WdFit fit;
    COLORREF matte, custom[16];
    WdRect grid, search_box, thumb;
    WCHAR query[WD_TITLE], toast[320];
    Palette colors;
    bool settings, favorites, dragging, status_pending, screenshot, mouse_leave, is_error;
    bool maximized, changing, ready, capture_ready, compact, details, reload_needed;
    bool popup, testing;
    int last_index, saved_focus;
    DWORD handled;
    int drag_offset;
} Library;

bool wd_worker_start(Worker *w, HWND owner);
void wd_worker_stop(Worker *w);
bool wd_submit(Worker *w, Task *task);
void wd_dispose(Task *task);
Batch *wd_import(HWND owner, HANDLE job, WCHAR **paths, int count, int64_t replace);
void wd_batch_free(Batch *batch);
void wd_sort(Library *ui);
WdItem *wd_selected(Library *ui);
WdItem *wd_find_item(Library *ui, int64_t id);
Poster *wd_cached(Library *ui, int64_t id);
const WCHAR *wd_title(const WdItem *item, WCHAR *out);
WdScreen *wd_screen(Library *ui);
void wd_library_draw(Library *ui);
void wd_palette(Library *ui);
void wd_choose(Library *ui, int pos);
const Action *wd_action(Library *ui, int id);
const WCHAR *wd_fit_name(WdFit fit);
void ui_toast(Library *ui,const WCHAR *text,bool error);
void ui_request(Library *ui,JobType type,WdCommand command);
void ui_redraw(Library *ui);
void ui_batch(Library *ui,WCHAR **paths,int count,int64_t link);
void ui_activate(Library *ui,int id);
void ui_drag(Library *ui,HDROP drop);
void ui_end_preview(Library *ui);
void ui_preview_event(Library *ui);
void ui_numbers_end(Library *ui);
bool ui_theme(Library *ui,bool toggle);
void ui_catalog(Library *ui,int64_t selected);
void ui_show_active(Library *ui);
void ui_reset(Library *ui);
void ui_menu(Library *ui,int id);
void ui_command(Library *ui,WdOperation op);
void ui_key(Library *ui,WPARAM key);
