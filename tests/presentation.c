#include "video.h"
#include <stdio.h>
#include <stdlib.h>
#include <dwmapi.h>

#define OK(call) do { hr=(call); if (FAILED(hr)) { fprintf(stderr,"line %d %s: %08lx\n",__LINE__,#call,(DWORD)hr); goto cleanup; } } while (0)
static LRESULT CALLBACK process(HWND w,UINT m,WPARAM a,LPARAM b)
{
    if (m==WM_ERASEBKGND) return 1;
    if (m==WM_MOUSEACTIVATE) return MA_NOACTIVATEANDEAT;
    if (m==WM_NCHITTEST) return HTTRANSPARENT;
    if (m==WM_PAINT) { PAINTSTRUCT ps; BeginPaint(w,&ps);EndPaint(w,&ps);return 0; }
    return DefWindowProcW(w,m,a,b);
}

static bool check(HWND target,bool reversed)
{
    DWORD pid;
    GetWindowThreadProcessId(target,&pid);
    if (pid!=GetCurrentProcessId()) abort();
    HDC dc=CreateCompatibleDC(nullptr);
    WdImage img={.w=640,.h=320};
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=640,
        .biHeight=-320,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    HBITMAP bm=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&img.pixels,nullptr,0);
    if (!dc || !bm || !img.pixels) {
        if (bm) DeleteObject(bm);
        if (dc) DeleteDC(dc);
        return false;
    }
    HBITMAP old=SelectObject(dc,bm);
    int ok=PrintWindow(target,dc,PW_RENDERFULLCONTENT);
    GdiFlush();
    uint32_t a=img.pixels[160*640+160],b=img.pixels[160*640+480];
    if (reversed) { uint32_t t=a; a=b; b=t; }
    bool red=((a>>16)&255)>220 && ((a>>8)&255)<30 && (a&255)<30;
    bool blue=((b>>16)&255)<30 && ((b>>8)&255)<30 && (b&255)>220;
    if (!ok || !red || !blue)
        fprintf(stderr,"Offscreen readback expected red and blue, got %06x and %06x\n",a&0xffffff,b&0xffffff);
    SelectObject(dc,old);
    DeleteObject(bm);
    DeleteDC(dc);
    return ok && red && blue;
}

static HRESULT run_test(WCHAR *path,int n)
{
    HRESULT hr=E_INVALIDARG;
    WdVideo *video=nullptr;
    WdSource *source=calloc(1,sizeof(*source));
    HANDLE file=INVALID_HANDLE_VALUE;
    DWORD ex=WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW;
    HINSTANCE instance=GetModuleHandleW(nullptr);
    HWND root=CreateWindowExW(ex,L"WdLocalTest",L"Test",WS_POPUP,-27000,-27000,640,320,nullptr,nullptr,instance,nullptr);
    HWND surface=n==0 ? root : CreateWindowExW(ex|(n==2?WS_EX_LAYERED:0),
      L"WdLocalTest",L"Test",WS_CHILD|WS_CLIPSIBLINGS,0,0,640,320,root,nullptr,instance,nullptr);
    if (!root || !surface || (n==2 && !SetLayeredWindowAttributes(surface,0,255,LWA_ALPHA))) goto cleanup;
    if (!source || !GetFullPathNameW(path,WD_PATH,source->path,nullptr)) goto cleanup;
    OK(wd_source_file(source,&file));
    OK(wd_video_open(&video,file,source));
    OK(wd_video_target(video,surface,640,320,WD_COVER,0));
    int64_t pts=0;
    for (int i=0;i<20;i++) {
        OK(wd_video_request(video));
        if (WaitForSingleObject(wd_video_event(video),4000)!=WAIT_OBJECT_0) { hr=E_FAIL;goto cleanup; }
        OK(wd_video_take(video,&pts));
        if (hr==S_FALSE) { hr=E_FAIL; goto cleanup; }
        OK(wd_video_present(video,1));
        if (!i) {
            ShowWindow(root,SW_SHOWNOACTIVATE);
            ShowWindow(surface,SW_SHOWNOACTIVATE);
        }
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        DwmFlush();
        if (i==6 || i==17) {
            // This HWND is the only capture target. No desktop or other apps.
            DwmFlush();
            if (!check(surface,i==17)) { hr=E_FAIL; goto cleanup; }
        }
        Sleep(20);
    }
    hr=S_OK;
cleanup:
    wd_video_close(video);
    DestroyWindow(root);
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    free(source);
    return hr;
}

int wmain(int argc,WCHAR **argv)
{
    if (argc!=2) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    WNDCLASSEXW wc={.cbSize=sizeof(wc),.hInstance=GetModuleHandleW(nullptr),.lpszClassName=L"WdLocalTest",.lpfnWndProc=process};
    if (!RegisterClassExW(&wc)) return 4;
    int failures=0;
    for (int i=0;i<3;i++) {
        HRESULT hr=run_test(argv[1],i);
        if (FAILED(hr)) {
            fprintf(stderr,"Presentation case %d failed with %08lx\n",i,(DWORD)hr);
            failures++;
        }
    }
    if (!failures) puts("Two successive color patterns verified on popup, child and layered child windows");
    CoUninitialize();
    return failures;
}
