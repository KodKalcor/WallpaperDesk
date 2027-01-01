#include "library.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <stdio.h>
#include <stdlib.h>

enum { CAPTURE=WM_APP+21, PROXY=5000, CAPTURE_TIMER=31 };
static Library state;
static const WCHAR *capture_path;
static int capture_width=1160,capture_height=756,capture_step;
static int result_code;
static WdStatus first_status;

static int pixel(const Library *ui,int dip)
{
    return MulDiv(dip,ui->dpi,96);
}
static int unit(const Library *ui,int px)
{
    return MulDiv(px,96,ui->dpi);
}

void ui_redraw(Library *ui)
{
    if (!ui->window) return;
    if (ui->screenshot) {
        if (!ui->capture_ready) PostMessageW(ui->window,CAPTURE,0,0);
        ui->capture_ready=true;
    } else InvalidateRect(ui->window,nullptr,FALSE);
}

void ui_toast(Library *ui,const WCHAR *text,bool error)
{
    wd_copy(ui->toast,WD_LEN(ui->toast),text);
    ui->is_error=error;
    SetTimer(ui->window,UI_TOAST,error ? 5400 : 2800,nullptr);
    ui_redraw(ui);
}

void ui_request(Library *ui,JobType type,WdCommand command)
{
    // The last mode selection may not yet be a worker task. Wait for the
    // whole edit sequence while keeping the display the user clicked on.
    if (type==JOB_COMMAND) {
        if (command.op==WD_PLAY_LIST && ui->list_busy) {
            ui->play_after_edit=command;
            return;
        }
        if (command.op==WD_PLAY_LIST || command.op==WD_STOP_LIST || command.op==WD_CANCEL ||
            command.op==WD_GROUP || command.op==WD_PROFILE || command.op==WD_CLEAR_ALL ||
            command.op==WD_SET || command.op==WD_CLEAR || command.op==WD_NEXT ||
            command.op==WD_PREVIOUS) ui->play_after_edit=(WdCommand){};
    }
    if (type==JOB_STATUS && ui->status_pending) {
        ui->status_again=true;
        return;
    }
    Task *t=calloc(1,sizeof(*t));
    if (!t) return;
    if (type==JOB_STATUS) ui->status_pending=true;
    if (type==JOB_COMMAND && command.op==WD_PREFS) {
        ui->writing_prefs++;
        ui->status.prefs=command.prefs;
    }
    *t=(Task){.type=type,.command=command};
    wd_submit(&ui->worker,t);
}

void ui_catalog(Library *ui,int64_t selected)
{
    ui->after_load=selected;
    ui_request(ui,JOB_CATALOG,(WdCommand){});
}

void ui_reset(Library *ui)
{
    ui_scale_leave(ui);
    ui->layouts=ui->playlists=ui->settings=ui->details=ui->favorites=false;
    ui->kind=ui->order=ui->access=ui->scroll=0;
    ui->query[0]=0;
    SetWindowTextW(ui->edit,L"");
    wd_sort(ui);
}

void ui_show_active(Library *ui)
{
    if (ui->active<0 || !ui->columns) return;
    int y=ui->active/ui->columns*ui->row_height;
    if (y<ui->scroll) ui->scroll=y;
    if (y+ui->row_height>ui->scroll+ui->grid.h)
        ui->scroll=y+ui->row_height-ui->grid.h;
    if (ui->scroll<0) ui->scroll=0;
}

static void clear_posters(Library *ui)
{
    for (size_t i=0;i<WD_LEN(ui->cache);i++) wd_texture_free(ui->cache[i].texture);
    memset(ui->cache,0,sizeof(ui->cache));
}

static void catalog_loaded(Library *ui,Task *job)
{
    WdItem **visible=calloc((size_t)job->catalog.count+1,sizeof(*visible));
    if (!visible) { ui_toast(ui,wd_error(E_OUTOFMEMORY),true); return; }
    free(ui->alphabetical);
    ui->alphabetical=nullptr;
    free(ui->visible);
    ui->visible=visible;
    wd_catalog_free(&ui->library);
    ui->library=job->catalog;
    if (ui->playlists && !ui->list_busy) ui_lists_load(ui,ui->list.info.id);
    job->catalog=(WdCatalog){};
    ui->ready=true;
    if (ui->after_load) ui->selected=ui->after_load;
    ui->after_load=0;
    wd_sort(ui);
    wd_choose(ui,ui->active);
    if (ui->screenshot && ui->scale.visible && !ui->scale.source) {
        for (int i=0;i<ui->count;i++) if (ui->visible[i]->kind==WD_VIDEO) {
            bool compare=ui->scale.comparing;
            ui_scale_open(ui,ui->visible[i]);
            if (compare) ui_scale_action(ui,UI_SCALE_COMPARE);
            break;
        }
    }
    if (ui->layouts && !ui->layout_busy) {
        if (ui->screenshot) ui_layouts_reset(ui);
        ui_layouts_load(ui);
    }
    ui_show_active(ui);
    ui->request=(unsigned)InterlockedIncrement(&ui->worker.generation);
    Task *t=calloc(1,sizeof(*t));
    if (t && ui->library.count) {
        *t=(Task){.type=JOB_MISSING,.serial=ui->request};
        wd_submit(&ui->worker,t);
    } else free(t);
}

static void update_status(Library *ui,Task *job)
{
    WdScreen *old=wd_screen(ui);
    int64_t previous=old ? old->asset.id : 0;
    HRESULT error=old ? old->error : S_OK;
    // A reply from a read issued before the last click may still be queued.
    // Keep every edit visible until the final preferences write completes.
    WdSettings newest=ui->status.prefs;
    bool topology=ui->status.topology!=job->status.topology;
    ui->status=job->status;
    if (ui->writing_prefs) ui->status.prefs=newest;
    if (ui->index>=ui->status.count) ui->index=0;
    if (ui->layouts && topology) {
        ui_layouts_reset(ui);
        ui_toast(ui,L"Состав экранов изменился. Проверьте выбор.",false);
    }
    WdScreen *s=wd_screen(ui);
    if (s && FAILED(s->error) && s->error!=error) ui_toast(ui,wd_error(s->error),true);
    if (s && s->asset.id!=previous && s->asset.id && !wd_find_item(ui,s->asset.id))
        ui_catalog(ui,s->asset.id);
    if (job->type==JOB_COMMAND && ui->status.deferred)
        ui_toast(ui,L"Изменения сохранены и вступят в силу после смены активного окна",false);
    else if (s && job->type==JOB_COMMAND && job->command.op==WD_SET && s->pending && s->reason!=WD_STARTING)
        ui_toast(ui,L"Обои сменятся после возобновления показа",false);
    if (ui->preview && (ui->status.manual!=WD_AUTO || ui->status.locked || ui->status.safe ||
         (ui->status.battery && ui->status.prefs.pause_battery))) ui_end_preview(ui);
}

static void received(Library *ui,Task *job)
{
    if (job->type==JOB_STATUS) {
        ui->status_pending=false;
        if (ui->status_again) {
            ui->status_again=false;
            ui_request(ui,JOB_STATUS,(WdCommand){});
        }
    }
    if (job->type==JOB_COMMAND && job->command.op==WD_PREFS && ui->writing_prefs) ui->writing_prefs--;
    if (job->type>=JOB_LIST_OPEN) ui_lists_received(ui,job);
    else if (job->type==JOB_BINDINGS) ui_controls_received(ui,job);
    else if (job->type>=JOB_PROFILES) ui_layouts_received(ui,job);
    else if (job->type==JOB_THUMB) {
        for (size_t i=0;i<WD_LEN(ui->cache);i++) {
            Poster *p=&ui->cache[i];
            if (p->serial!=job->serial || p->id!=job->id) continue;
            p->w=job->image.w;
            p->h=job->image.h;
            p->texture=wd_texture(ui->draw,&job->image);
            p->serial=0;
            break;
        }
    } else if (FAILED(job->result)) {
        if (job->type==JOB_COMMAND) ui_request(ui,JOB_STATUS,(WdCommand){});
        ui_toast(ui,wd_error(job->result),true);
        if (job->type==JOB_FAVORITE) ui_catalog(ui,ui->selected);
        if (job->type==JOB_CATALOG) ui->ready=true;
    } else if (job->type==JOB_STATUS || job->type==JOB_COMMAND) update_status(ui,job);
    else if (job->type==JOB_DELETE) {
        ui->selected=0;
        ui_catalog(ui,0);
        ui_toast(ui,L"Запись удалена. Файл остался на диске.",false);
    } else if (job->type==JOB_CATALOG) catalog_loaded(ui,job);
    else if (job->type==JOB_MISSING && job->serial==ui->request) {
        for (int i=0;i<job->catalog.count;i++) {
            WdItem *it=&job->catalog.items[i];
            WdItem *dest=wd_find_item(ui,it->id);
            if (dest) dest->missing=it->missing;
        }
        wd_sort(ui);
    }
    wd_dispose(job);
    ui_redraw(ui);
}

static void imported(Library *ui)
{
    Batch *batch=ui->batch;
    if (!batch) return;
    WaitForSingleObject(batch->thread,INFINITE);
    int64_t id=batch->latest;
    if (batch->replace && batch->success) {
        clear_posters(ui);
        ui_request(ui,JOB_COMMAND,(WdCommand){.op=WD_REFRESH,.asset={.id=id}});
    }
    if (id) {
        ui_reset(ui);
        ui_catalog(ui,id);
    }
    WCHAR message[320];
    if (batch->failed && !batch->success && !batch->duplicates)
        swprintf(message,WD_LEN(message),L"%ls  (0x%08lX)",wd_error(batch->error),(DWORD)batch->error);
    else if (batch->count==1 && batch->duplicates) wcscpy(message,L"Файл уже есть в библиотеке");
    else if (batch->count==1 && batch->success)
        wcscpy(message,batch->replace ? L"Файл обновлён" : L"Обои добавлены в библиотеку");
    else swprintf(message,WD_LEN(message),L"Добавлено %d   ·   Повторных %d   ·   Ошибок %d",
                  batch->success,batch->duplicates,batch->failed);
    ui_toast(ui,message,batch->failed>0);
    wd_batch_free(batch);
    ui->batch=nullptr;
    ui_redraw(ui);
}

static bool inside(WdRect r,int x,int y)
{
    return x>=r.x && y>=r.y && x<r.x+r.w && y<r.y+r.h;
}

static int hit(Library *ui,int x,int y)
{
    for (int i=ui->action_count-1;i>=0;i--)
        if (inside(ui->actions[i].bounds,x,y)) return ui->actions[i].id;
    return 0;
}

static void scroll(Library *ui,int amount)
{
    if (ui->layouts) return;
    int *value=ui->settings ? &ui->settings_scroll : ui->playlists ? &ui->list_scroll : &ui->scroll;
    int limit=ui->settings ? ui->settings_max : ui->playlists ? ui->list_max : ui->maximum;
    *value+=amount;
    if (*value<0) *value=0;
    if (*value>limit) *value=limit;
    ui->hot=0;
    ui_redraw(ui);
}

// Each visible custom action has a matching native button. Windows supplies its
// accessible name, focus and invoke behavior. All pixels come from one shared surface.
static LRESULT CALLBACK proxy_proc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data)
{
    (void)id;
    Library *ui=(Library *)data;
    if (msg==WM_NCHITTEST) return HTTRANSPARENT;
    if (msg==WM_PAINT) { ValidateRect(w,nullptr); return 0; }
    if (msg==WM_ERASEBKGND) return TRUE;
    if (msg==WM_SETFOCUS && !ui->changing) {
        int i=GetDlgCtrlID(w)-PROXY;
        if (i>=0 && i<UI_ACTIONS) ui->focus=ui->binding[i];
        ui_redraw(ui);
    }
    return DefSubclassProc(w,msg,wp,lp);
}

static void controls(Library *ui)
{
    ui->changing=true;
    WdRect search=ui->search_box;
    if (search.w && (GetFocus()==ui->edit || ui->query[0])) {
        SetWindowPos(ui->edit,HWND_TOP,pixel(ui,search.x),pixel(ui,search.y),
            pixel(ui,search.w),pixel(ui,search.h),SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOCOPYBITS);
        InvalidateRect(ui->edit,nullptr,TRUE);
    } else if (IsWindowVisible(ui->edit)) ShowWindow(ui->edit,SW_HIDE);
    // Retain a control's identity when filtering adds or removes other actions.
    // The accessible window and the action behind it must change together.
    bool used[UI_ACTIONS]={};
    for (int n=0;n<ui->action_count;n++) {
        Action *a=&ui->actions[n];
        a->proxy=-1;
        if (a->bounds.h<=0 || (a->id==UI_SEARCH && IsWindowVisible(ui->edit))) continue;
        for (int i=0;i<UI_ACTIONS && ui->buttons[i];i++) if (!used[i] && ui->binding[i]==a->id) {
            used[i]=true;
            a->proxy=i;
            break;
        }
    }
    for (int i=0;i<UI_ACTIONS;i++) if (!used[i] && ui->binding[i]) {
        ui->binding[i]=0;
        if (ui->buttons[i]) ShowWindow(ui->buttons[i],SW_HIDE);
    }
    int next=0;
    for (int n=0;n<ui->action_count;n++) {
        Action *a=&ui->actions[n];
        if (a->bounds.h<=0 || (a->id==UI_SEARCH && IsWindowVisible(ui->edit))) continue;
        if (a->proxy<0) {
            while (next<UI_ACTIONS && used[next]) next++;
            if (next==UI_ACTIONS) break;
            a->proxy=next++;
        }
        int i=a->proxy;
        HWND button=ui->buttons[i];
        if (!button) {
            button=CreateWindowExW(WS_EX_TRANSPARENT,L"BUTTON",a->name,WS_CHILD|BS_OWNERDRAW|WS_TABSTOP,
                0,0,0,0,ui->window,(HMENU)(INT_PTR)(PROXY+i),GetModuleHandleW(nullptr),nullptr);
            if (!button) continue;
            SetWindowSubclass(button,proxy_proc,1,(DWORD_PTR)ui);
            ui->buttons[i]=button;
        } else {
            WCHAR text[128];
            GetWindowTextW(button,text,WD_LEN(text));
            if (wcscmp(text,a->name)) SetWindowTextW(button,a->name);
        }
        WdRect r=a->bounds;
        WdRect pos={pixel(ui,r.x),pixel(ui,r.y),pixel(ui,r.w),pixel(ui,r.h)};
        if (ui->binding[i]!=a->id || memcmp(&pos,&ui->placement[i],sizeof(pos))) {
            ui->binding[i]=a->id;
            ui->placement[i]=pos;
            SetWindowPos(button,nullptr,pos.x,pos.y,pos.w,pos.h,
                         SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW|SWP_NOREDRAW);
        }
    }
    ui->changing=false;
}

static void font(Library *ui)
{
    HFONT previous=ui->edit_font;
    ui->edit_font=CreateFontW(-pixel(ui,14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,
        DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    SendMessageW(ui->edit,WM_SETFONT,(WPARAM)ui->edit_font,TRUE);
    if (previous) DeleteObject(previous);
    if (ui->icon) DestroyIcon(ui->icon);
    if (ui->large_icon) DestroyIcon(ui->large_icon);
    ui->large_icon=nullptr;
    int size=pixel(ui,34);
    ui->icon=LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),IMAGE_ICON,size,size,0);
}

static bool paint(Library *ui,HDC dc,RECT rect)
{
    ui->width=unit(ui,rect.right);
    ui->height=unit(ui,rect.bottom);
    if (ui->width<1 || ui->height<1 || !ui->draw) return false;
    ui->maximized=IsZoomed(ui->window)!=FALSE;
    if (!wd_begin(ui->draw,dc,rect,ui->dpi/96.f,ui->colors.paper)) return false;
    wd_library_draw(ui);
    if (!wd_end(ui->draw)) {
        clear_posters(ui);
        ui_scale_lost(ui);
        wd_canvas_free(ui->draw);
        ui->draw=wd_canvas();
        if (ui->draw) ui_redraw(ui);
        return false;
    }
    DrawIconEx(dc,pixel(ui,22),pixel(ui,13),ui->icon,pixel(ui,34),pixel(ui,34),0,nullptr,DI_NORMAL);
    WdRect mark=ui->about_icon;
    if (mark.w) {
        if (!ui->large_icon)
            ui->large_icon=LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),IMAGE_ICON,
                                      pixel(ui,mark.w),pixel(ui,mark.h),0);
        int save=SaveDC(dc);
        IntersectClipRect(dc,0,pixel(ui,ui->width<1025 ? 116 : 60),pixel(ui,ui->width),pixel(ui,ui->height-67));
        DrawIconEx(dc,pixel(ui,mark.x),pixel(ui,mark.y),ui->large_icon ? ui->large_icon : ui->icon,
                   pixel(ui,mark.w),pixel(ui,mark.h),0,nullptr,DI_NORMAL);
        RestoreDC(dc,save);
    }
    return true;
}

static void capture(Library *ui)
{
    ui->capture_ready=false;
    if (!ui->ready || !capture_path || ui->list_busy || ui->layout_busy || ui->scale.thread) return;
    if (ui->playlists && capture_step>0 && capture_step<=(int)ui->list.info.count) {
        ui->step=capture_step-1;
        ui->list_reveal=true;
    }
    HDC dc=CreateCompatibleDC(nullptr);
    WdImage image={.w=capture_width,.h=capture_height};
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=image.w,
        .biHeight=-image.h,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    HBITMAP bm=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&image.pixels,nullptr,0);
    HBITMAP old=SelectObject(dc,bm);
    RECT client={0,0,image.w,image.h};
    bool ok=paint(ui,dc,client);
    GdiFlush();
    bool waiting=false;
    for (size_t i=0;i<WD_LEN(ui->cache);i++) if (ui->cache[i].serial) waiting=true;
    if (!waiting && ok) ok=SUCCEEDED(wd_image_save(&image,capture_path));
    SelectObject(dc,old);
    DeleteObject(bm);
    DeleteDC(dc);
    if (!waiting || !ok) {
        result_code=ok ? 0 : 5;
        PostMessageW(ui->window,WM_CLOSE,0,0);
    }
}

static void tab(Library *ui,bool backwards)
{
    if (!ui->action_count) return;
    int pos=backwards ? 0 : -1;
    for (int i=0;i<ui->action_count;i++) if (ui->actions[i].id==ui->focus) pos=i;
    for (int n=0;n<ui->action_count;n++) {
        pos=(pos+(backwards ? -1 : 1)+ui->action_count)%ui->action_count;
        const Action *a=&ui->actions[pos];
        if (a->bounds.h<=0 || (a->id>=UI_TILE && a->id!=UI_TILE+ui->active)) continue;
        ui->focus=a->id;
        if (a->id==UI_SEARCH) ui_activate(ui,UI_SEARCH);
        else if (a->proxy>=0 && ui->buttons[a->proxy]) SetFocus(ui->buttons[a->proxy]);
        break;
    }
    ui_redraw(ui);
}

void ui_key(Library *ui,WPARAM key)
{
    bool ctrl=GetKeyState(VK_CONTROL)<0;
    bool shift=GetKeyState(VK_SHIFT)<0;
    if (key==VK_TAB) { tab(ui,shift); return; }
    if (ctrl && key=='F') {
        ui_scale_leave(ui);
        ui->layouts=ui->playlists=ui->settings=ui->details=false;
        ui->focus=UI_SEARCH;
        ui_redraw(ui);
        UpdateWindow(ui->window);
        ui_activate(ui,UI_SEARCH);
        return;
    }
    if (ctrl && key=='R') { ui_activate(ui,UI_RULES); return; }
    if (ctrl && key=='U') {
        if (!shift) ui_activate(ui,UI_SCALE);
        else if (wd_action(ui,UI_LIST_RESTORE)) ui_activate(ui,UI_LIST_RESTORE);
        return;
    }
    if (ctrl && key=='K') { ui_activate(ui,UI_KEYS); return; }
    if (ctrl && key=='M') { ui_activate(ui,UI_LAYOUTS); return; }
    if (ctrl && key=='L') { ui_activate(ui,UI_PLAYLISTS); return; }
    if (ctrl && key=='O') { ui_activate(ui,UI_ADD); return; }
    if (ctrl && key=='P') { ui_activate(ui,UI_PAUSE); return; }
    if (ctrl && key==VK_OEM_COMMA) { ui_activate(ui,UI_PREFS); return; }
    if (key==VK_F5) {
        if (ui->settings && ui->settings_page==UI_UPDATES) ui_activate(ui,UI_CHECK_UPDATE);
        else ui_catalog(ui,ui->selected);
        return;
    }
    if (key==VK_F1) { ui_activate(ui,UI_INFO); return; }
    if (key==VK_ESCAPE) {
        if (ui->toast[0]) ui->toast[0]=0;
        else if (ui->scale.visible) ui_activate(ui,UI_SCALE_BACK);
        else if (ui->settings && ui->settings_page!=UI_GENERAL) ui_activate(ui,UI_GENERAL);
        else if (ui->layouts || ui->settings || ui->details || ui->playlists) ui->layouts=ui->playlists=ui->settings=ui->details=false;
        else if (ui->query[0]) SetWindowTextW(ui->edit,L"");
        else if (GetFocus()!=ui->edit) PostMessageW(ui->window,WM_CLOSE,0,0);
        SetFocus(ui->window);
        ui->focus=0;
        ui_redraw(ui);
        return;
    }
    if (GetFocus()==ui->edit) {
        if (key==VK_RETURN || key==VK_DOWN) {
            SetFocus(ui->window);
            ui->focus=UI_TILE+ui->active;
            ui_redraw(ui);
        }
        return;
    }
    if (ui->playlists && (!ui->focus || (ui->focus>=UI_STEP && ui->focus<UI_STEP_END))) {
        if (key==VK_RETURN) { ui_activate(ui,UI_LIST_EDIT); return; }
        if (key==VK_DELETE) { ui_activate(ui,UI_LIST_REMOVE); return; }
        if (key==VK_INSERT) { ui_activate(ui,UI_LIST_ADD); return; }
    }
    if ((key==VK_RETURN || key==VK_SPACE) && ui->focus>0 && ui->focus<UI_TILE) {
        ui_activate(ui,ui->focus);
        return;
    }
    if (ui->scale.visible) { ui_scale_key(ui,key); return; }
    if (ui->layouts) {
        if (key>='1' && key<'1'+(WPARAM)ui->status.count) ui_activate(ui,UI_LAYOUT_NUM+(int)key-'1');
        else if (ctrl && key=='S') ui_activate(ui,UI_LAYOUT_SAVE);
        else if (key==VK_RETURN) ui_activate(ui,UI_LAYOUT_APPLY);
        return;
    }
    if (ui->playlists) {
        if (key==VK_UP || key==VK_DOWN) {
            int dir=key==VK_UP ? -1 : 1;
            if (ctrl) ui_activate(ui,dir<0 ? UI_LIST_UP : UI_LIST_DOWN);
            else if (ui->step+dir>=0 && ui->step+dir<(int)ui->list.info.count) {
                ui->focus=UI_STEP+ui->step+dir;
                ui_activate(ui,ui->focus);
            }
        }
        if (key==VK_PRIOR || key==VK_NEXT) scroll(ui,key==VK_PRIOR ? -ui->grid.h : ui->grid.h);
        return;
    }
    if (ui->settings) {
        if (ui->focus==UI_VOLUME && (key==VK_LEFT || key==VK_RIGHT || key==VK_HOME || key==VK_END)) {
            int value=(int)ui->status.prefs.volume;
            ui_set_volume(ui,key==VK_HOME ? 0 : key==VK_END ? 100 : value+(key==VK_LEFT ? -1 : 1));
            return;
        }
        if (key==VK_DOWN || key==VK_NEXT) scroll(ui,100);
        if (key==VK_UP || key==VK_PRIOR) scroll(ui,-100);
        return;
    }
    if (key==VK_RETURN) { ui_activate(ui,UI_APPLY); return; }
    if (key==VK_SPACE) { ui_activate(ui,UI_PREVIEW); return; }
    if (key==VK_DELETE) { ui_activate(ui,UI_DELETE); return; }
    if (key=='F') { ui_activate(ui,UI_FAVORITE); return; }
    if (key==VK_APPS || (shift && key==VK_F10)) { ui_activate(ui,UI_MORE); return; }
    if (ui->count<=0) return;
    int next=ui->active;
    switch (key) {
    case VK_LEFT: next--; break;
    case VK_RIGHT: next++; break;
    case VK_UP: next-=ui->columns; break;
    case VK_DOWN: next+=ui->columns; break;
    case VK_HOME: next=0; break;
    case VK_END: next=ui->count-1; break;
    case VK_NEXT: next+=ui->columns*2; break;
    case VK_PRIOR: next-=ui->columns*2; break;
    default: return;
    }
    wd_choose(ui,next<0 ? 0 : next>=ui->count ? ui->count-1 : next);
    ui->focus=UI_TILE+ui->active;
    ui_show_active(ui);
    ui_redraw(ui);
}

static LRESULT frame_hit(Library *ui,LPARAM lp)
{
    POINT pt={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    ScreenToClient(ui->window,&pt);
    int x=unit(ui,pt.x),y=unit(ui,pt.y);
    int w=ui->width,h=ui->height;
    if (!IsZoomed(ui->window)) {
        if (y<6) return x<9 ? HTTOPLEFT : x>=w-9 ? HTTOPRIGHT : HTTOP;
        if (y>=h-6) return x<9 ? HTBOTTOMLEFT : x>=w-9 ? HTBOTTOMRIGHT : HTBOTTOM;
        if (x<6) return HTLEFT;
        if (x>=w-6) return HTRIGHT;
    }
    if (y<60 && !hit(ui,x,y)) return HTCAPTION;
    return HTCLIENT;
}

static void drag_volume(Library *ui,int x)
{
    const Action *a=wd_action(ui,UI_VOLUME);
    if (!a || a->bounds.w<=20) return;
    int value=MulDiv(x-a->bounds.x-10,100,a->bounds.w-20);
    ui->volume=value<0 ? 0 : value>100 ? 100 : value;
    ui_redraw(ui);
}

static void move_pointer(Library *ui,int x,int y)
{
    if (ui->down==UI_SCALE_SPLIT) { ui_scale_slide(ui,x); return; }
    if (ui->adjusting) { drag_volume(ui,x); return; }
    if (ui->dragging) {
        int start=ui->settings ? 65 : ui->grid.y;
        int range=(ui->settings ? ui->height-137 : ui->grid.h-10)-ui->thumb.h;
        int max=ui->settings ? ui->settings_max : ui->playlists ? ui->list_max : ui->maximum;
        int pos=ui->settings ? ui->settings_scroll : ui->playlists ? ui->list_scroll : ui->scroll;
        if (range>0) scroll(ui,MulDiv(y-start-ui->drag_offset,max,range)-pos);
        return;
    }
    int id=hit(ui,x,y);
    if (id!=ui->hot) { ui->hot=id; ui_redraw(ui); }
    if (!ui->mouse_leave) {
        TRACKMOUSEEVENT options={sizeof(options),TME_LEAVE,ui->window,0};
        TrackMouseEvent(&options);
        ui->mouse_leave=true;
    }
}

static LRESULT CALLBACK window_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp)
{
    Library *ui=&state;
    if (msg==WM_NCCREATE) {
        ui->window=window;
        return TRUE;
    }
    if (msg==WM_NCCALCSIZE && wp) {
        if (IsZoomed(window)) {
            NCCALCSIZE_PARAMS *params=(NCCALCSIZE_PARAMS *)lp;
            MONITORINFO m={.cbSize=sizeof(m)};
            if (GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&m))
                params->rgrc[0]=m.rcWork;
        }
        return 0;
    }
    if (msg==WM_GETMINMAXINFO) {
        MINMAXINFO *size=(MINMAXINFO *)lp;
        size->ptMinTrackSize=(POINT){pixel(ui,530),pixel(ui,560)};
        return 0;
    }
    if (msg==WM_NCHITTEST && ui->width>0) return frame_hit(ui,lp);
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(window,&ps);
        RECT r;
        GetClientRect(window,&r);
        bool drawn=paint(ui,dc,r);
        EndPaint(window,&ps);
        if (drawn && !ui->screenshot) controls(ui);
        return 0;
    }
    case WM_SIZE:
        if (wp!=SIZE_MINIMIZED) ui_redraw(ui);
        return 0;
    case WM_DPICHANGED: {
        ui->dpi=HIWORD(wp);
        font(ui);
        RECT *r=(RECT *)lp;
        SetWindowPos(window,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOACTIVATE|SWP_NOZORDER);
        ui_redraw(ui);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (ui->edit) ui_theme(ui,false);
        return 0;
    case WM_CTLCOLOREDIT:
        if ((HWND)lp==ui->edit) {
            unsigned fg=ui->colors.ink,bg=ui->colors.panel;
            SetTextColor((HDC)wp,RGB(fg>>16,fg>>8,fg));
            SetBkColor((HDC)wp,RGB(bg>>16,bg>>8,bg));
            return (LRESULT)ui->edit_brush;
        }
        break;
    case WM_COMMAND:
        if ((HWND)lp==ui->edit && ui->edit) {
            if (HIWORD(wp)==EN_CHANGE) {
                GetWindowTextW(ui->edit,ui->query,WD_LEN(ui->query));
                ui->scroll=0;
                wd_sort(ui);
                ui_redraw(ui);
            }
            if (HIWORD(wp)==EN_KILLFOCUS || HIWORD(wp)==EN_SETFOCUS) ui_redraw(ui);
            return 0;
        }
        if (LOWORD(wp)>=PROXY && HIWORD(wp)==BN_CLICKED) {
            int i=LOWORD(wp)-PROXY;
            if (i<UI_ACTIONS && ui->binding[i] && ui->buttons[i]==(HWND)lp) {
                if (ui->changing) PostMessageW(window,UI_ACTIVATE,ui->binding[i],0);
                else ui_activate(ui,ui->binding[i]);
            }
            return 0;
        }
        break;
    case WM_SETCURSOR:
        if (LOWORD(lp)==HTCLIENT) {
            SetCursor(LoadCursorW(nullptr,ui->hot==UI_SEARCH ? IDC_IBEAM :
                ui->hot==UI_SCALE_SPLIT ? IDC_SIZEWE : ui->hot ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        move_pointer(ui,unit(ui,GET_X_LPARAM(lp)),unit(ui,GET_Y_LPARAM(lp)));
        return 0;
    case WM_MOUSELEAVE:
        ui->mouse_leave=false;
        ui->hot=0;
        ui_redraw(ui);
        return 0;
    case WM_MOUSEWHEEL:
        scroll(ui,-MulDiv(GET_WHEEL_DELTA_WPARAM(wp),93,WHEEL_DELTA));
        return 0;
    case WM_LBUTTONDOWN: {
        int x=unit(ui,GET_X_LPARAM(lp)),y=unit(ui,GET_Y_LPARAM(lp));
        ui->focus=0;
        ui->down=hit(ui,x,y);
        if (ui->down==UI_SCALE_SPLIT) ui_scale_slide(ui,x);
        if (ui->down==UI_VOLUME) {
            ui->adjusting=true;
            drag_volume(ui,x);
        }
        if (inside(ui->thumb,x,y)) {
            ui->dragging=true;
            ui->drag_offset=y-ui->thumb.y;
        }
        SetFocus(window);
        SetCapture(window);
        ui_redraw(ui);
        return 0;
    }
    case WM_CAPTURECHANGED:
        ui->adjusting=false;
        ui->dragging=false;
        ui->down=0;
        return 0;
    case WM_LBUTTONUP: {
        if (ui->down==UI_SCALE_SPLIT) {
            ui_scale_slide(ui,unit(ui,GET_X_LPARAM(lp)));
            ui->down=0;
            ReleaseCapture();
            return 0;
        }
        if (ui->adjusting) {
            drag_volume(ui,unit(ui,GET_X_LPARAM(lp)));
            ui->adjusting=false;
            ui->down=0;
            ReleaseCapture();
            ui_set_volume(ui,ui->volume);
            return 0;
        }
        int id=hit(ui,unit(ui,GET_X_LPARAM(lp)),unit(ui,GET_Y_LPARAM(lp)));
        bool go=ui->down && ui->down==id && !ui->dragging;
        ui->down=0;
        ui->dragging=false;
        ReleaseCapture();
        if (go) ui_activate(ui,id);
        ui_redraw(ui);
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        int id=hit(ui,unit(ui,GET_X_LPARAM(lp)),unit(ui,GET_Y_LPARAM(lp)));
        if (id>=UI_STEP && id<UI_STEP_END) { ui_activate(ui,id); ui_activate(ui,UI_LIST_EDIT); }
        else if (id>=UI_TILE && id<UI_STAR) ui_activate(ui,UI_APPLY);
        else if (id) ui_activate(ui,id);
        return 0;
    }
    case WM_CONTEXTMENU:
        if (lp!=-1) {
            POINT pt={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            ScreenToClient(window,&pt);
            int id=hit(ui,unit(ui,pt.x),unit(ui,pt.y));
            if (id>=UI_TILE && id<UI_STAR) {
                wd_choose(ui,id-UI_TILE);
                ui_redraw(ui);
                ui_menu(ui,UI_MORE);
            }
        }
        return 0;
    case WM_DROPFILES: ui_drag(ui,(HDROP)wp); return 0;
    case UI_TASK: received(ui,(Task *)lp); return 0;
    case UI_PROGRESS: ui_redraw(ui); return 0;
    case UI_IMPORTED: imported(ui); return 0;
    case UI_ACTIVATE: ui_activate(ui,(int)wp); return 0;
    case CAPTURE: if (ui->screenshot) capture(ui); return 0;
    case WD_NOTIFY:
        if ((wp==1 || wp==3 || wp==4) && !ui->testing) {
            ShowWindow(window,IsIconic(window) ? SW_RESTORE : SW_SHOW);
            SetForegroundWindow(window);
        }
        if (wp==2) ui_catalog(ui,ui->selected);
        if (wp==3 || wp==4) ui_activate(ui,wp==3 ? UI_UPDATES : UI_INFO);
        ui_request(ui,JOB_STATUS,(WdCommand){});
        return 0;
    case WM_TIMER:
        KillTimer(window,wp);
        if (wp==UI_TOAST) { ui->toast[0]=0; ui_redraw(ui); }
        if (wp==UI_NUMBERS) ui_numbers_end(ui);
        if (wp==UI_SCALE_TIMER) ui_scale_tick(ui);
        if (wp==CAPTURE_TIMER && ui->screenshot) { result_code=6; PostMessageW(window,WM_CLOSE,0,0); }
        return 0;
    case WM_CLOSE: if (ui_scale_confirm_close(ui)) PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(window,msg,wp,lp);
}

static bool dispatch_key(Library *ui,MSG *msg)
{
    if (msg->message!=WM_KEYDOWN || ui->preview || !IsWindowEnabled(ui->window)) return false;
    WPARAM key=msg->wParam;
    if (GetFocus()==ui->edit && key!=VK_TAB && key!=VK_ESCAPE && key!=VK_RETURN && key!=VK_DOWN &&
        !(GetKeyState(VK_CONTROL)<0 && (key=='F' || key=='O' || key=='P' || key=='L' || key=='K' || key=='R' || key=='M' || key=='U'))) return false;
    ui_key(ui,key);
    return true;
}

static void messages(Library *ui)
{
    bool active=true;
    while (active) {
        HANDLE events[]={ui->player.status,ui->player.process};
        DWORD n=ui->preview ? 2 : 0;
        DWORD timeout=ui->preview && ui->player.shared->state==WD_LOADING ? WD_READY_MS+1 : INFINITE;
        DWORD result=MsgWaitForMultipleObjectsEx(n,events,timeout,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_FAILED) break;
        if (n && result!=WAIT_OBJECT_0+n) ui_preview_event(ui);
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if (msg.message==WM_QUIT) { active=false; break; }
            if (dispatch_key(ui,&msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

static bool create_window(Library *ui,HINSTANCE instance)
{
    WNDCLASSEXW wc={.cbSize=sizeof(wc),.lpfnWndProc=window_proc,.hInstance=instance,
        .lpszClassName=WD_LIBRARY,.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101)),.style=CS_DBLCLKS|CS_OWNDC,
        .hCursor=LoadCursorW(nullptr,IDC_ARROW)};
    if (!RegisterClassExW(&wc)) return false;
    ui->dpi=ui->screenshot ? 96 : (int)GetDpiForSystem();
    POINT pt;
    GetCursorPos(&pt);
    MONITORINFO info={.cbSize=sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(pt,MONITOR_DEFAULTTOPRIMARY),&info);
    WdRect work=wd_rect(info.rcWork);
    int w=pixel(ui,1160),h=pixel(ui,756);
    if (w>work.w-32) w=work.w-32;
    if (h>work.h-32) h=work.h-32;
    HWND window=CreateWindowExW(WS_EX_APPWINDOW,WD_LIBRARY,WD_ID,WS_OVERLAPPEDWINDOW,
        work.x+(work.w-w)/2,work.y+(work.h-h)/2,w,h,nullptr,nullptr,instance,nullptr);
    if (!window) return false;
    if (!ui->screenshot) ui->dpi=(int)GetDpiForWindow(window);
    SetWindowPos(window,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    ui->edit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,
        0,0,0,0,window,(HMENU)(INT_PTR)UI_SEARCH,instance,nullptr);
    if (!ui->edit) return false;
    SendMessageW(ui->edit,EM_SETLIMITTEXT,WD_TITLE-1,0);
    SendMessageW(ui->edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
    font(ui);
    ui_theme(ui,false);
    ui->draw=wd_canvas();
    return ui->draw && wd_worker_start(&ui->worker,window);
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE prior,PWSTR cmd,int show)
{
    (void)prior; (void)cmd; (void)show;
    wd_initialize();
    if (FAILED(OleInitialize(nullptr))) return 1;
    INITCOMMONCONTROLSEX init={sizeof(init),ICC_STANDARD_CLASSES|ICC_HOTKEY_CLASS};
    InitCommonControlsEx(&init);
    Library *ui=&state;
    ui->active=-1;
    ui->testing=GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0) &&
                GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_UI",nullptr,0);
    int argc;
    WCHAR **args=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (args && argc==3 && !wcscmp(args[1],L"--updater")) {
        int rc=wd_upgrade_worker(args[2]);
        LocalFree(args);
        OleUninitialize();
        return rc;
    }
    if (args && argc>=3 && !wcscmp(args[1],L"--capture") &&
        GetEnvironmentVariableW(L"WALLPAPERDESK_TEST_DIR",nullptr,0)) {
        ui->screenshot=true;
        capture_path=args[2];
        if (GetFileAttributesW(capture_path)!=INVALID_FILE_ATTRIBUTES) return 4;
        ui->settings_page=argc>=4 && !wcscmp(args[3],L"updates") ? UI_UPDATES :
            argc>=4 && !wcscmp(args[3],L"about") ? UI_INFO : UI_GENERAL;
        ui->settings=ui->settings_page!=UI_GENERAL || (argc>=4 && !wcscmp(args[3],L"settings"));
        ui->layouts=argc>=4 && !wcscmp(args[3],L"layouts");
        ui->playlists=argc>=4 && !wcscmp(args[3],L"playlists");
        ui->scale.comparing=argc>=4 && !wcscmp(args[3],L"compare");
        ui->scale.visible=ui->scale.comparing || (argc>=4 && !wcscmp(args[3],L"upscale"));
        if (argc>=6) {
            capture_width=_wtoi(args[4]);
            capture_height=_wtoi(args[5]);
            if (capture_width<530 || capture_height<540 || capture_width>4096 || capture_height>2160) return 4;
            if (argc>=7 && ui->playlists) capture_step=_wtoi(args[6]);
        }
    } else if (args && argc==2 && (!wcscmp(args[1],L"--updates") || !wcscmp(args[1],L"--about"))) {
        ui->settings=true;
        ui->settings_page=!wcscmp(args[1],L"--updates") ? UI_UPDATES : UI_INFO;
    } else if (!args || argc!=2 || wcscmp(args[1],L"--library")) return 2;
    if (FAILED(wd_call((WdCommand){},&first_status))) return 3;
    ui->status=first_status;
    if (!create_window(ui,instance)) return 4;
    DragAcceptFiles(ui->window,TRUE);
    WdScreen *s=wd_screen(ui);
    ui_catalog(ui,s ? s->asset.id : 0);
    if (ui->screenshot) SetTimer(ui->window,CAPTURE_TIMER,10000,nullptr);
    else {
        if (ui->testing) SetWindowPos(ui->window,HWND_BOTTOM,-31000,-31000,1160,756,
                                      SWP_NOACTIVATE|SWP_SHOWWINDOW);
        else ShowWindow(ui->window,SW_SHOW);
        UpdateWindow(ui->window);
    }
    messages(ui);
    ui_scale_close(ui);
    ui_end_preview(ui);
    ui_numbers_end(ui);
    wd_batch_free(ui->batch);
    wd_worker_stop(&ui->worker);
    clear_posters(ui);
    wd_profiles_free(&ui->profiles);
    wd_lists_free(&ui->sources);
    wd_lists_free(&ui->lists);
    wd_catalog_free(&ui->library);
    free(ui->alphabetical);
    free(ui->visible);
    wd_canvas_free(ui->draw);
    DestroyWindow(ui->window);
    DeleteObject(ui->edit_font);
    DeleteObject(ui->edit_brush);
    if (ui->icon) DestroyIcon(ui->icon);
    if (ui->large_icon) DestroyIcon(ui->large_icon);
    ui->large_icon=nullptr;
    LocalFree(args);
    OleUninitialize();
    return result_code;
}
