#include "draw.h"
#include <stdio.h>
#include <stdlib.h>

// Inspect software Direct2D output on a separate, never activated desktop.
#define CHECK(e) do { if (!(e)) { fprintf(stderr,"paint:%d %s (win=%lu)\n", \
    __LINE__,#e,GetLastError()); goto cleanup; } } while (0)
static WdCanvas *draw;
static int visits;
static bool good,owned;
static HDC first;
static unsigned background=0x203040;
static float scale=1.f;

static bool picture(HDC dc,RECT r,unsigned color,float size)
{
    if (!wd_begin(draw,dc,r,size,color)) return false;
    wd_fill(draw,BOX(8,8,18,18),0,0xF04020);
    wd_fill(draw,BOX(36,8,16,16),0,0x2D9EC4);
    wd_clip(draw,BOX(60,12,16,16));
    wd_fill(draw,BOX(52,0,42,38),0,0x11DE55);
    wd_unclip(draw);
    wd_text(draw,BOX(8,40,130,26),L"Кадр 127",14,WD_BOLD,WD_LEFT,WHITE);
    return wd_end(draw);
}

static LRESULT CALLBACK paint(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_ERASEBKGND) return TRUE;
    if (msg!=WM_PAINT) return DefWindowProcW(w,msg,wp,lp);
    PAINTSTRUCT ps={};
    RECT r;
    HDC dc=BeginPaint(w,&ps);
    if (!first) first=dc;
    if (!dc || (owned && dc!=first) || !GetClientRect(w,&r) || !picture(dc,r,background,scale))
        good=false;
    ++visits;
    EndPaint(w,&ps);
    return 0;
}

static bool check_color(HDC dc,int x,int y,unsigned rgb)
{
    COLORREF got=GetPixel(dc,x,y);
    COLORREF expected=RGB(rgb>>16,rgb>>8,rgb);
    if (got==expected) return true;
    fprintf(stderr,"draw %d pixel (%d,%d) actual %08lx expected %08lx\n",
            visits,x,y,(DWORD)got,(DWORD)expected);
    return false;
}

static bool inspect(HWND w,int width,int height,unsigned bottom)
{
    GdiFlush();
    HDC dc=GetDCEx(w,nullptr,DCX_CACHE|DCX_CLIPSIBLINGS);
    if (!dc) return false;
    bool ok=check_color(dc,1,1,background) && check_color(dc,width-2,height-2,bottom) &&
        check_color(dc,(int)(scale*12),(int)(scale*13),0xF04020) &&
        check_color(dc,(int)(scale*45),(int)(scale*14),0x2D9EC4) &&
        check_color(dc,(int)(scale*68),(int)(scale*19),0x11DE55);
    ReleaseDC(w,dc);
    return ok;
}

static bool memory_bitmap(void)
{
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=320,.biHeight=-200,
                                .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    void *bits=nullptr;
    HBITMAP image=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    HGDIOBJ old=image ? SelectObject(dc,image) : nullptr;
    bool ok=old && picture(dc,(RECT){0,0,320,200},0x887744,1.f) &&
            check_color(dc,1,1,0x887744) && check_color(dc,12,13,0xF04020);
    if (old) SelectObject(dc,old);
    if (image) DeleteObject(image);
    if (dc) DeleteDC(dc);
    return ok;
}

static bool exercise(bool keep)
{
    bool ok=false;
    HINSTANCE exe=GetModuleHandleW(nullptr);
    WNDCLASSEXW wc={.cbSize=sizeof(wc),.lpfnWndProc=paint,.hInstance=exe,
                    .lpszClassName=L"WdCanvasTest",.style=CS_DBLCLKS|(keep?CS_OWNDC:0)};
    HWND w=nullptr;
    good=true;
    owned=keep;
    first=nullptr;
    visits=0;
    CHECK(RegisterClassExW(&wc));
    CHECK((draw=wd_canvas()));
    w=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,wc.lpszClassName,L"",WS_POPUP,
                      7,7,320,200,nullptr,nullptr,exe,nullptr);
    CHECK(w);
    ShowWindow(w,SW_SHOWNOACTIVATE);
    DWORD initial=0,peak=0;
    unsigned bottom=background;
    for (int i=0;i<256;i++) {
        int width=320+(i/16%3)*137,height=200+(i/16%4)*59;
        if (i==128) {
            ShowWindow(w,SW_HIDE);
            ShowWindow(w,SW_SHOWNOACTIVATE);
        }
        if (!(i%16)) {
            CHECK(SetWindowPos(w,nullptr,7+i%32,7+i%27,width,height,SWP_NOACTIVATE|SWP_NOZORDER));
            scale=1.f+.25f*(float)(i/16%5);
        }
        background=0x214062u+((unsigned)i<<8)+(unsigned)i*239;
        int previous=visits;
        RECT partial={0,0,77,87};
        const RECT *area=i%4==3 ? &partial : nullptr;
        CHECK(RedrawWindow(w,area,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOERASE));
        CHECK(good && visits>previous);
        // A partial update changes the top left only. Use a separate
        // DC to verify the rest of the window still holds the old color.
        if (!area) bottom=background;
        CHECK(inspect(w,width,height,bottom));
        // A memory DC can be recycled between captures. Rebind it every
        // time and make sure that the next normal paint works as well.
        if (i%24==9) {
            CHECK(memory_bitmap());
            CHECK(memory_bitmap());
        }
        DWORD used=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        if (!i) initial=used;
        if (used>peak) peak=used;
    }
    printf("private %d, %d paints, GDI initial %lu peak %lu\n",keep,visits,initial,peak);
    CHECK(peak<=initial+6);
    ok=true;
cleanup:
    wd_canvas_free(draw);
    draw=nullptr;
    if (w) DestroyWindow(w);
    UnregisterClassW(wc.lpszClassName,exe);
    return ok;
}

int wmain(void)
{
    wd_initialize();
    WCHAR name[96];
    swprintf(name,WD_LEN(name),L"WdPaint-%lu-%llu",GetCurrentProcessId(),GetTickCount64());
    HDESK saved=GetThreadDesktop(GetCurrentThreadId());
    HDESK desktop=CreateDesktopW(name,nullptr,nullptr,0,
        DESKTOP_CREATEWINDOW|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS|DESKTOP_ENUMERATE,nullptr);
    if (!desktop || !SetThreadDesktop(desktop)) {
        if (desktop) CloseDesktop(desktop);
        puts("Private desktop unavailable");
        return 77;
    }
    bool normal=exercise(false);
    bool private_dc=exercise(true);
    if (!SetThreadDesktop(saved) || !CloseDesktop(desktop)) return 1;
    return normal && private_dc ? 0 : 1;
}
