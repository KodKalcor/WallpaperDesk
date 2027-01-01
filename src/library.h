#pragma once
#include "draw.h"
#include "ipc.h"
#include "child.h"
#include "bindings.h"
#include "scale_job.h"
#include <shellapi.h>

enum {
    UI_TASK=WM_APP+12, UI_IMPORTED, UI_PROGRESS, UI_ACTIVATE=WM_APP+22, UI_SEARCH=100,
    UI_LIBRARY, UI_PREFS, UI_SCREEN, UI_ADD, UI_SORT, UI_ALL, UI_PHOTOS, UI_VIDEOS,
    UI_FAV_ONLY, UI_ACCESS, UI_FAVORITE, UI_MORE, UI_MODE, UI_MATTE, UI_APPLY, UI_CLEAR,
    UI_PAUSE, UI_MENU, UI_NEXT, UI_INFO, UI_RESUME, UI_PICK, UI_RELINK, UI_DELETE,
    UI_PREVIEW, UI_BACK, UI_RESET, UI_CANCEL, UI_IDENTIFY, UI_COVERED, UI_BATTERY,
    UI_AUTOSTART, UI_REPORT, UI_THEME, UI_EXAMPLES, UI_STOP_IMPORT, UI_ZOOM,
    UI_MINIMIZE, UI_MAXIMIZE, UI_CLOSE, UI_OPEN_FOLDER, UI_CLEAR_SEARCH,
    UI_SOUND, UI_VOLUME, UI_SPEAKER, UI_RULES, UI_KEYS, UI_UNLOAD_AFTER, UI_VOLUME_LEVEL=170, UI_SPEAKER_ID=185,
    UI_PRESET=200, UI_FPS=220, UI_TARGET=240, UI_FIT=260, UI_ORDER=280, UI_AVAILABLE=300, UI_GPU=320,
    UI_GENERAL=204, UI_UPDATES, UI_CHECK_UPDATE, UI_DOWNLOAD, UI_INSTALL, UI_LATER,
    UI_UPDATE_SAVE, UI_UPDATE_RESET, UI_HISTORY, UI_UPDATE_MODE=214,
    UI_AUTHOR=225, UI_PUBLISHER, UI_PROJECT, UI_LICENSE, UI_KEY_HELP, UI_LINK_UPDATES, UI_SYNC_HIDDEN,
    UI_SCALE, UI_SCALE_START, UI_SCALE_CANCEL, UI_SCALE_BACK, UI_SCALE_RESULT, UI_SCALE_PROGRESS, UI_SCALE_USE,
    UI_SCALE_COMPARE,
    UI_UNLOAD_DELAY=330,
    UI_PLAYLISTS=350, UI_LIST_CHOOSE, UI_LIST_NEW, UI_LIST_RENAME, UI_LIST_DELETE, UI_LIST_PLAY,
    UI_LIST_STOP, UI_LIST_PREV, UI_LIST_ADD, UI_LIST_EDIT, UI_LIST_REMOVE, UI_LIST_UP, UI_LIST_DOWN,
    UI_LIST_FROM_FILE, UI_LIST_IMPORT, UI_LIST_EXPORT, UI_LIST_EVENTS, UI_LIST_RESTORE,
    UI_LIST_MODE=370, UI_STEP=400, UI_STEP_END=UI_STEP+WD_STEPS,
    UI_LAYOUTS=920, UI_LAYOUT_ALL, UI_LAYOUT_SOURCE, UI_LAYOUT_APPLY, UI_LAYOUT_SAVE,
    UI_PROFILE_PICK, UI_PROFILE_APPLY, UI_PROFILE_DELETE, UI_LAYOUT_CHOOSE, UI_LAYOUT_MODE=940,
    UI_LAYOUT_MONITOR=950, UI_LAYOUT_NUM=960, UI_LAYOUT_END=970,
    UI_FADE, UI_FADE_MS, UI_FADE_LAST=981,
    UI_SCALE_SIZE, UI_SCALE_DETAIL=UI_SCALE_SIZE+WD_SCALE_COUNT,
    UI_SCALE_SPLIT=990, UI_SCALE_ZOOM, UI_SCALE_DONE, UI_SCALE_FRAME, UI_SCALE_FRAME_END=UI_SCALE_FRAME+3,
    UI_SCALE_SAVE_AS, UI_TILE=1000, UI_STAR=2000000
};

enum { UI_CACHE=48, UI_ACTIONS=256, UI_TOAST=1, UI_IMPORT_TIMER=2, UI_FOCUS=3, UI_NUMBERS=4,
       UI_SCALE_TIMER=5 };
static_assert(UI_SCALE_DETAIL+WD_DETAIL_COUNT<=UI_SCALE_SPLIT && UI_SCALE_COMPARE<UI_TARGET &&
              UI_SCALE_FRAME_END<=UI_TILE);
typedef enum { JOB_STATUS, JOB_COMMAND, JOB_CATALOG, JOB_THUMB, JOB_MISSING,
               JOB_FAVORITE, JOB_DELETE, JOB_BINDINGS, JOB_PROFILES, JOB_PROFILE_SAVE, JOB_PROFILE_DELETE,
               JOB_LIST_OPEN, JOB_LIST_SAVE, JOB_LIST_DELETE, JOB_LIST_RESTORE,
               JOB_LIST_IMPORT, JOB_LIST_EXPORT } JobType;

typedef enum { EDIT_READ, EDIT_SAVE, EDIT_DELETE, EDIT_UP, EDIT_DOWN, EDIT_RETRY } EditOp;
typedef struct {
    WdRule rule;
    WdShortcut key;
    WdBindings loaded;
    EditOp op;
    bool keys;
    WCHAR target[WD_PATH];
} BindingJob;

typedef struct Task {
    struct Task *next;
    JobType type;
    WdCommand command;
    BindingJob *binding;
    WdStatus status;
    WdCatalog catalog;
    WdProfiles profiles;
    WCHAR name[WD_SET_NAME];
    WdLists lists;
    WdPlaylist *list;
    WCHAR *plan_file;
    WdImage image;
    HRESULT result;
    int64_t id;
    bool enabled;
    unsigned serial,step;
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
typedef struct { int id, proxy; WdRect bounds; WCHAR name[128]; } Action;
typedef struct {
    unsigned paper, panel, ink, muted, faint, line, soft, hover, blue, tint, ok, danger, on_blue;
    bool dark, contrast;
} Palette;
typedef struct {
    int64_t source,output,playlist,revision;
    int step;
    WdScaleTarget target;
    WdFit fit;
    bool manual_size;
    WdDetail detail;
    HANDLE thread;
    WdScaleWork *work;
    HRESULT error;
    bool visible,cached,stopping;
    bool comparing,zoom;
    int split,patch_w,patch_h;
    unsigned sample,sample_ms;
    HRESULT sample_error;
    WdTexture *images[2];
} ScalePanel;
typedef struct {
    HWND window,edit,buttons[UI_ACTIONS], preview, control_dialog;
    unsigned control_serial;
    WdChild player;
    WdSource *preview_source;
    HWND numbers[WD_MAX_OUTPUTS];
    HFONT edit_font;
    HBRUSH edit_brush;
    HICON icon, large_icon;
    WdCanvas *draw;
    WdStatus status;
    WdCatalog library;
    ScalePanel scale;
    WdProfiles profiles;
    WdLists sources;
    int64_t profile, layout_list;
    WdAssignment layout_preview;
    unsigned layout_mask;
    WdLayout layout_mode;
    bool layouts, layout_busy, layout_current;
    WdLists lists;
    WdPlaylist list;
    int64_t add_media, mode_list;
    WdCommand play_after_edit;
    int list_scroll,list_max,step,requested_mode;
    bool playlists, list_busy, list_reveal;
    Worker worker;
    Batch *batch;
    WdItem **visible,**alphabetical;
    Poster cache[UI_CACHE];
    int count, index, active, width, height, dpi, order, access, kind;
    int scroll, maximum, columns, row_height, hot, down, focus, pending_focus;
    int settings_scroll, settings_max;
    int settings_page;
    WdUpdateMode update_choice;
    bool update_edit, status_again;
    WdRect about_icon;
    int64_t selected, after_load;
    unsigned serial, use, request, writing_prefs;
    Action actions[UI_ACTIONS];
    int binding[UI_ACTIONS];
    WdRect placement[UI_ACTIONS];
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
    int drag_offset, volume;
    bool adjusting;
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
void ui_delay_text(WCHAR *text,size_t cap,unsigned seconds);
void ui_fade_text(WCHAR *text,size_t cap,unsigned ms);
void ui_set_volume(Library *ui,int volume);
void ui_command(Library *ui,WdOperation op);
void ui_key(Library *ui,WPARAM key);
void ui_scale_open(Library *ui,WdItem *v);
WdScaleChoice ui_scale_choice(Library *ui,const WdItem *v);
void ui_scale_action(Library *ui,int id);
void ui_scale_tick(Library *ui);
void ui_scale_leave(Library *ui);
void ui_scale_lost(Library *ui);
void ui_scale_slide(Library *ui,int x);
void ui_scale_key(Library *ui,WPARAM key);
void ui_scale_close(Library *ui);
bool ui_scale_confirm_close(Library *ui);
bool ui_pick_layout_file(Library *ui,WdAssignment *asset);
bool ui_ask_name(Library *ui,const WCHAR *title,WCHAR *name);
void ui_controls(Library *ui,bool keyboard);
void ui_controls_received(Library *ui,Task *job);
void ui_layouts_load(Library *ui);
void ui_layouts_reset(Library *ui);
void ui_layouts_received(Library *ui,Task *job);
void ui_layouts_action(Library *ui,int id);
const WdProfile *ui_profile(const Library *ui);
const WCHAR *ui_layout_name(WdLayout mode);
WdCommand ui_layout_choice(Library *ui);
void ui_lists_load(Library *ui,int64_t id);
void ui_lists_received(Library *ui,Task *job);
void ui_lists_action(Library *ui,int id);
bool ui_lists_can_replace(Library *ui);
bool ui_lists_use_copy(Library *ui);
const WCHAR *ui_order_name(int mode);
int ui_list_mode(const WdListInfo *info);
