#include "desktop.h"
#include <dwmapi.h>
#include <limits.h>

static bool same_owner(HWND hwnd, DWORD pid)
{
    DWORD owner=0;
    return hwnd && GetWindowThreadProcessId(hwnd,&owner) && owner==pid;
}

static bool is_class(HWND hwnd,const WCHAR *name)
{
    WCHAR actual[64];
    return GetClassNameW(hwnd,actual,WD_LEN(actual)) && !wcscmp(actual,name);
}

static bool find_layer(WdDesktop *d)
{
    HWND desktop=d->owner;
    HWND icons=FindWindowExW(desktop,nullptr,L"SHELLDLL_DefView",nullptr);
    HWND worker=FindWindowExW(desktop,nullptr,L"WorkerW",nullptr);
    LONG_PTR style=GetWindowLongPtrW(desktop,GWL_EXSTYLE);
    if ((style & WS_EX_NOREDIRECTIONBITMAP) && same_owner(icons,d->pid) && same_owner(worker,d->pid)) {
        d->raised=true;
        d->parent=desktop;
        d->icons=icons;
        d->worker=worker;
        return true;
    }
    // Older shells keep the icon layer in a separate top-level window.
    HWND top=nullptr;
    while ((top=FindWindowExW(nullptr,top,nullptr,nullptr))) {
        if (!same_owner(top,d->pid) || (top!=desktop && !is_class(top,L"WorkerW"))) continue;
        icons=FindWindowExW(top,nullptr,L"SHELLDLL_DefView",nullptr);
        if (!same_owner(icons,d->pid)) continue;
        if (top==desktop && (style & WS_EX_NOREDIRECTIONBITMAP)) return false;
        worker=FindWindowExW(nullptr,top,L"WorkerW",nullptr);
        if (!same_owner(worker,d->pid) || !IsWindowVisible(worker) ||
            FindWindowExW(worker,nullptr,L"SHELLDLL_DefView",nullptr)) return false;
        d->parent=worker;
        d->worker=worker;
        d->icons=icons;
        return true;
    }
    return false;
}

bool wd_desktop(WdDesktop *d, bool request)
{
    *d=(WdDesktop){.owner=FindWindowW(L"Progman",nullptr)};
    if (!d->owner || !GetWindowThreadProcessId(d->owner,&d->pid) ||
        !same_owner(GetShellWindow(),d->pid)) return false;
    if (find_layer(d)) return true;
    if (!request) return false;
    // Undocumented Explorer request. Never reparent or hide any of Explorer's own windows.
    DWORD_PTR result=0;
    for (int step=0;step<2;step++) {
        if (!SendMessageTimeoutW(d->owner,0x052c,0x0d,step,SMTO_ABORTIFHUNG|SMTO_BLOCK,500,&result))
            return false;
    }
    return find_layer(d);
}

HWND wd_window(WdDesktop *d, const WCHAR *name, WdRect r, void *data,bool translucent)
{
    DWORD ex=WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT;
    DWORD style=WS_POPUP;
    HWND parent=nullptr;
    if (d) {
        if (!wd_desktop(d,true)) return nullptr;
        parent=d->parent;
        POINT point={r.x,r.y};
        RECT area;
        if (!ScreenToClient(parent,&point) || !GetClientRect(parent,&area) ||
            point.x<0 || point.y<0 || point.x+r.w>area.right || point.y+r.h>area.bottom)
            return nullptr;
        r.x=point.x;
        r.y=point.y;
        style=WS_CHILD|WS_CLIPSIBLINGS;
        if (d->raised) ex|=WS_EX_LAYERED;
    }
    if (translucent) ex|=WS_EX_LAYERED;
    HWND hwnd=CreateWindowExW(ex,name,WD_ID,style,r.x,r.y,r.w,r.h,parent,nullptr,
                              GetModuleHandleW(nullptr),data);
    if (!hwnd) return nullptr;
    if ((ex&WS_EX_LAYERED) && !SetLayeredWindowAttributes(hwnd,0,translucent ? 0 : 255,LWA_ALPHA)) {
        DestroyWindow(hwnd);
        return nullptr;
    }
    return hwnd;
}

bool wd_reveal(HWND hwnd, const WdDesktop *d)
{
    if (!d) return IsWindow(hwnd)!=FALSE; // An off-screen test surface stays hidden.
    if (!same_owner(d->icons,d->pid) || !same_owner(d->worker,d->pid) || GetParent(hwnd)!=d->parent)
        return false;
    HWND after=d->raised ? d->icons : HWND_TOP;
    if (!SetWindowPos(hwnd,after,0,0,0,0,SWP_SHOWWINDOW|SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE))
        return false;
    if (d->raised && GetWindow(hwnd,GW_HWNDPREV)!=d->icons) return false;
    return IsWindowVisible(hwnd)!=FALSE;
}

typedef struct {
    const WdOutput *outputs;
    int count;
    bool *covered, *fullscreen;
    HWND front,shell;
    DWORD self;
    unsigned used;
    WdRect windows[WD_MAX_OCCLUDERS];
} Visibility;

static bool visible_frame(HWND hwnd,WdRect *bounds)
{
    RECT rect,region;
    if (FAILED(DwmGetWindowAttribute(hwnd,DWMWA_EXTENDED_FRAME_BOUNDS,&rect,sizeof(rect))) &&
        !GetWindowRect(hwnd,&rect)) return false;
    // A shaped window can leave the desktop visible inside its bounding rectangle.
    // ERROR is also the normal response for a window without a custom region.
    int shape=GetWindowRgnBox(hwnd,&region);
    if (shape==NULLREGION || shape==COMPLEXREGION) return false;
    if (shape==SIMPLEREGION) {
        RECT outer;
        if (!GetWindowRect(hwnd,&outer) || !OffsetRect(&region,outer.left,outer.top) ||
            !IntersectRect(&rect,&rect,&region)) return false;
    }
    if (IsRectEmpty(&rect) || (int64_t)rect.right-rect.left>INT_MAX ||
        (int64_t)rect.bottom-rect.top>INT_MAX) return false;
    *bounds=wd_rect(rect);
    return true;
}

static BOOL CALLBACK check_window(HWND hwnd, LPARAM context)
{
    Visibility *v=(Visibility *)context;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || (v->shell && GetParent(hwnd)==v->shell)) return TRUE;
    LONG_PTR ex=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    if (ex & (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) return TRUE;
    if ((ex&WS_EX_TOOLWINDOW) && hwnd!=v->front) return TRUE;
    if (ex&WS_EX_LAYERED) {
        DWORD flags=0;
        BYTE alpha=0;
        if (!GetLayeredWindowAttributes(hwnd,nullptr,&alpha,&flags) ||
            (flags&LWA_COLORKEY) || ((flags&LWA_ALPHA) && alpha<255)) return TRUE;
    }
    WCHAR name[64];
    if (same_owner(hwnd,v->self) || !GetClassNameW(hwnd,name,WD_LEN(name)) ||
        !wcscmp(name,L"Progman") || !wcscmp(name,L"WorkerW") ||
        !wcscmp(name,L"Shell_TrayWnd") || !wcscmp(name,L"Shell_SecondaryTrayWnd")) return TRUE;
    DWORD cloaked=0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked)
        return TRUE;
    WdRect bounds;
    if (!visible_frame(hwnd,&bounds)) return TRUE;
    if (v->used<WD_MAX_OCCLUDERS) v->windows[v->used++]=bounds;
    for (int i=0;i<v->count;i++) {
        bool full=wd_covers(bounds,v->outputs[i].bounds);
        if (full || wd_covers(bounds,v->outputs[i].work)) v->covered[i]=true;
        if (full && hwnd==v->front) *v->fullscreen=true;
    }
    return TRUE;
}

void wd_visibility(const WdOutput *outputs,int count,bool *covered,bool *fullscreen)
{
    memset(covered,0,(size_t)count*sizeof(bool));
    *fullscreen=false;
    Visibility v={.outputs=outputs,.count=count,.covered=covered,.fullscreen=fullscreen,
                  .front=GetForegroundWindow(),.shell=GetShellWindow(),.self=GetCurrentProcessId()};
    EnumWindows(check_window,(LPARAM)&v);
    for (int i=0;i<count && v.used>1;i++) {
        if (!covered[i]) covered[i]=wd_covers_many(v.windows,v.used,outputs[i].work);
    }
}
