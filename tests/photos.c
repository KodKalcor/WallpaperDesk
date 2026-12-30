// Optional integration checks. tools/test-photos.ps1 prepares the fixtures.
#include "image.h"
#include "com.h"
#include <stdio.h>
#include <stdlib.h>
#include <wincodec.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"photos:%d %s\n",__LINE__,#test); hr=E_FAIL; goto cleanup; } } while (0)
#define OK(call) do { hr=(call); if (FAILED(hr)) { fprintf(stderr,"photos:%d %s: %08lx\n",__LINE__,#call,(DWORD)hr); goto cleanup; } } while (0)

// Encode with the optional Windows HEIF extension. Only the test writes HEIC.
static HRESULT make_heic(const WCHAR *path)
{
    IWICImagingFactory *f=nullptr;
    IWICStream *stream=nullptr;
    IWICBitmapEncoder *encoder=nullptr;
    IWICBitmapFrameEncode *frame=nullptr;
    IWICBitmap *bitmap=nullptr;
    WdImage pixels={};
    HRESULT hr;
    CHECK(GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES);
    CHECK(wd_image_new(&pixels,640,360,RGB(255,0,0)));
    for (int y=0;y<360;y++) for (int x=320;x<640;x++) pixels.pixels[y*640+x]=0xff0000ff;
    OK(CoCreateInstance(&CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                        &IID_IWICImagingFactory,(void **)&f));
    OK(IWICImagingFactory_CreateStream(f,&stream));
    OK(IWICStream_InitializeFromFilename(stream,path,GENERIC_WRITE));
    OK(IWICImagingFactory_CreateEncoder(f,&GUID_ContainerFormatHeif,&GUID_VendorMicrosoft,&encoder));
    OK(IWICBitmapEncoder_Initialize(encoder,(IStream *)stream,WICBitmapEncoderNoCache));
    OK(IWICBitmapEncoder_CreateNewFrame(encoder,&frame,nullptr));
    OK(IWICBitmapFrameEncode_Initialize(frame,nullptr));
    OK(IWICBitmapFrameEncode_SetSize(frame,640,360));
    GUID pixel=GUID_WICPixelFormat32bppBGR;
    OK(IWICBitmapFrameEncode_SetPixelFormat(frame,&pixel));
    OK(IWICImagingFactory_CreateBitmapFromMemory(f,640,360,&GUID_WICPixelFormat32bppBGR,
                                                 640*4,640*360*4,(BYTE *)pixels.pixels,&bitmap));
    OK(IWICBitmapFrameEncode_WriteSource(frame,(IWICBitmapSource *)bitmap,nullptr));
    OK(IWICBitmapFrameEncode_Commit(frame));
    OK(IWICBitmapEncoder_Commit(encoder));
cleanup:
    WD_RELEASE_COM(bitmap);
    WD_RELEASE_COM(frame);
    WD_RELEASE_COM(encoder);
    WD_RELEASE_COM(stream);
    WD_RELEASE_COM(f);
    wd_image_free(&pixels);
    return hr;
}

static bool color(const WdImage *image,int x,int y,int r,int g,int b)
{
    if (!image->pixels || x<0 || y<0 || x>=image->w || y>=image->h) return false;
    uint32_t v=image->pixels[y*image->w+x];
    return (v>>24)==255 && abs((int)((v>>16)&255)-r)<=22 &&
        abs((int)((v>>8)&255)-g)<=22 && abs((int)(v&255)-b)<=22;
}

static HRESULT check_photo(const WCHAR *path,const WCHAR *mode)
{
    HRESULT hr;
    WdSource *s=calloc(1,sizeof(*s));
    WdImage image={},poster={},panel={};
    HANDLE file=INVALID_HANDLE_VALUE;
    bool rotate=!wcscmp(mode,L"rotate"),alpha=!wcscmp(mode,L"alpha");
    int w=rotate ? 360 : 640,h=rotate ? 640 : 360;
    CHECK(s && GetFullPathNameW(path,WD_PATH,s->path,nullptr));
    if (!wcscmp(mode,L"heic")) OK(make_heic(s->path));
    OK(wd_source_file(s,&file));
    CHECK(s->kind==WD_PHOTO);
    hr=wd_image_read(file,s,&image,w,h,WD_STRETCH,RGB(0,255,0),false);
    if (!wcscmp(mode,L"reject")) {
        CHECK(FAILED(hr) && !image.pixels);
        hr=S_OK;
        goto cleanup;
    }
    CHECK(SUCCEEDED(hr) && s->width==w && s->height==h);
    CHECK(color(&image,64,64,255,0,0));
    CHECK(color(&image,w-64,h-64,0,alpha ? 255 : 0,alpha ? 0 : 255));
    OK(wd_image_read(file,s,&poster,0,0,WD_CONTAIN,RGB(0,255,0),true));
    CHECK(poster.w<=WD_THUMB_W && poster.h<=WD_THUMB_H);
    CHECK(color(&poster,poster.w/4,poster.h/4,255,0,0));
    CHECK(color(&poster,poster.w*3/4,poster.h*3/4,0,alpha ? 255 : 0,alpha ? 0 : 255));
    WdRect full={-w/2,-h/2,w,h},quarter={0,0,w/2,h/2};
    OK(wd_image_panel(file,s,&panel,full,quarter,WD_COVER,RGB(0,255,0)));
    CHECK(color(&panel,panel.w/2,panel.h/2,0,alpha ? 255 : 0,alpha ? 0 : 255));
    printf("%ls %ls: %dx%d, thumbnail, matte and crop OK\n",wd_file_label(s->path),mode,w,h);
cleanup:
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    wd_image_free(&image);
    wd_image_free(&poster);
    wd_image_free(&panel);
    free(s);
    return hr;
}

int wmain(int argc,WCHAR **argv)
{
    if (argc!=3) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    HRESULT hr=check_photo(argv[1],argv[2]);
    CoUninitialize();
    return FAILED(hr) ? 1 : 0;
}
