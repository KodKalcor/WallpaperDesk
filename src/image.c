#include "image.h"
#include "com.h"
#include <wincodec.h>
#include <stdlib.h>
#include <string.h>

HRESULT wd_source_file(WdSource *s, HANDLE *file)
{
    WdKind kind;
    WdStamp stamp;
    *file = INVALID_HANDLE_VALUE;
    if (!wd_file_kind(s->path, &kind)) return WD_E_FORMAT;
    bool busy;
    *file = wd_try_source(s->path, &stamp, s->id ? nullptr : s->path, &busy);
    if (*file == INVALID_HANDLE_VALUE) return busy ? WD_E_BUSY : WD_E_MOVED;
    HRESULT hr = S_OK;
    if (s->id && (kind != s->kind || memcmp(&s->stamp, &stamp, sizeof(stamp)))) hr = WD_E_MOVED;
    else if (!stamp.bytes) hr = WD_E_FORMAT;
    else if (stamp.bytes > (kind == WD_VIDEO ? 4096ULL : 64ULL) * 1024 * 1024) hr = WD_E_TOO_BIG;
    if (FAILED(hr)) {
        CloseHandle(*file);
        *file = INVALID_HANDLE_VALUE;
    } else {
        s->kind = kind;
        s->stamp = stamp;
    }
    return hr;
}

void wd_image_free(WdImage *image)
{
    free(image->pixels);
    *image = (WdImage){};
}

static uint32_t bg_pixel(COLORREF c)
{
    return 0xff000000u | ((uint32_t)GetRValue(c)<<16) | (GetGValue(c)<<8) | GetBValue(c);
}

bool wd_image_new(WdImage *image, int w, int h, COLORREF background)
{
    if (!wd_valid_bitmap((unsigned)w, (unsigned)h)) return false;
    size_t count = (size_t)w * (h + 1);
    uint32_t *p = malloc(count * sizeof(*p));
    if (!p) return false;
    uint32_t fill = bg_pixel(background);
    for (size_t i=0; i<count; i++) p[i]=fill;
    *image = (WdImage){w,h,p};
    return true;
}

void wd_image_paint(HDC dc, const WdImage *im, WdRect dst, WdRect src)
{
    if (!im || !im->pixels || dst.w < 1 || dst.h < 1) return;
    BITMAPINFO info = {.bmiHeader={
        .biSize=sizeof(BITMAPINFOHEADER), .biWidth=im->w, .biHeight=-im->h,
        .biPlanes=1, .biBitCount=32, .biCompression=BI_RGB
    }};
    if (dst.w == im->w && dst.h == im->h && src.w == im->w && src.h == im->h) {
        SetDIBitsToDevice(dc,dst.x,dst.y,im->w,im->h,0,0,0,im->h,im->pixels,&info,DIB_RGB_COLORS);
    } else {
        int quality = SetStretchBltMode(dc,HALFTONE);
        SetBrushOrgEx(dc,0,0,nullptr);
        StretchDIBits(dc,dst.x,dst.y,dst.w,dst.h,src.x,src.y,src.w,src.h,
                      im->pixels,&info,DIB_RGB_COLORS,SRCCOPY);
        SetStretchBltMode(dc,quality);
    }
}

static HRESULT factory(IWICImagingFactory **out)
{
    return CoCreateInstance(&CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                            &IID_IWICImagingFactory,(void **)out);
}

static WICBitmapTransformOptions orientation(IWICBitmapFrameDecode *frame,bool tiff)
{
    static const WICBitmapTransformOptions map[] = {
        WICBitmapTransformRotate0, WICBitmapTransformRotate0,
        WICBitmapTransformFlipHorizontal, WICBitmapTransformRotate180,
        WICBitmapTransformFlipVertical, WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal,
        WICBitmapTransformRotate90, WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal,
        WICBitmapTransformRotate270
    };
    IWICMetadataQueryReader *meta = nullptr;
    UINT value = 1;
    if (SUCCEEDED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame,&meta))) {
        PROPVARIANT tag = {};
        const WCHAR *key=tiff ? L"/ifd/{ushort=274}" : L"/app1/ifd/{ushort=274}";
        if (SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(meta,key,&tag))
            && tag.vt == VT_UI2 && tag.uiVal < WD_LEN(map)) value=tag.uiVal;
        PropVariantClear(&tag);
    }
    WD_RELEASE_COM(meta);
    return map[value];
}

static void matte(WdImage *image, WdRect target, COLORREF bg)
{
    const unsigned r=GetRValue(bg), g=GetGValue(bg), b=GetBValue(bg);
    for (int y=0;y<target.h;y++) {
        BYTE *p = (BYTE *)(image->pixels + (target.y+y)*image->w + target.x);
        for (int x=0;x<target.w;x++,p+=4) {
            unsigned a = 255u - p[3];
            if (a) {
                p[0] += (BYTE)((b*a+127)/255);
                p[1] += (BYTE)((g*a+127)/255);
                p[2] += (BYTE)((r*a+127)/255);
                p[3] = 255;
            }
        }
    }
}

static HRESULT decode(IWICImagingFactory *f, IWICBitmapDecoder *decoder, WdSource *src,
                      WdImage *image, WdRect canvas, WdRect panel, WdFit fit, COLORREF bg, bool thumbnail)
{
    HRESULT hr;
    IWICBitmapFrameDecode *frame = nullptr;
    IWICBitmapFlipRotator *rot = nullptr;
    IWICBitmapClipper *clip = nullptr;
    IWICBitmapScaler *scaler = nullptr;
    IWICFormatConverter *convert = nullptr;
    GUID format;
    UINT w, h, count;
    WD_TRY(IWICBitmapDecoder_GetContainerFormat(decoder,&format));
    bool jpeg = IsEqualGUID(&format,&GUID_ContainerFormatJpeg);
    bool tiff=IsEqualGUID(&format,&GUID_ContainerFormatTiff);
    WD_REQUIRE(jpeg || IsEqualGUID(&format,&GUID_ContainerFormatPng) ||
        (src && (tiff || IsEqualGUID(&format,&GUID_ContainerFormatBmp) ||
                 IsEqualGUID(&format,&GUID_ContainerFormatWebp) ||
                 IsEqualGUID(&format,&GUID_ContainerFormatHeif))),WD_E_FORMAT);
    WD_TRY(IWICBitmapDecoder_GetFrameCount(decoder,&count));
    WD_REQUIRE(count == 1,WD_E_FORMAT);
    WD_TRY(IWICBitmapDecoder_GetFrame(decoder,0,&frame));
    IWICBitmapSource *pixels = (IWICBitmapSource *)frame;
    WD_TRY(IWICBitmapSource_GetSize(pixels,&w,&h));
    WD_REQUIRE(wd_valid_bitmap(w,h),WD_E_TOO_BIG);
    if (!src) WD_REQUIRE(w<=WD_THUMB_W && h<=WD_THUMB_H,WD_E_TOO_BIG);
    WICBitmapTransformOptions transform=(jpeg || tiff) && src ?
        orientation(frame,tiff) : WICBitmapTransformRotate0;
    if (transform) {
        WD_TRY(IWICImagingFactory_CreateBitmapFlipRotator(f,&rot));
        WD_TRY(IWICBitmapFlipRotator_Initialize(rot,pixels,transform));
        pixels = (IWICBitmapSource *)rot;
        WD_TRY(IWICBitmapSource_GetSize(pixels,&w,&h));
    }
    if (src) {
        src->width=(int)w;
        src->height=(int)h;
    }
    if (thumbnail) {
        WdRect size = wd_fit((int)w,(int)h,WD_THUMB_W,WD_THUMB_H,WD_CONTAIN).target;
        panel=canvas=(WdRect){0,0,size.w<(int)w ? size.w : (int)w,size.h<(int)h ? size.h : (int)h};
        fit = WD_STRETCH;
    }
    int width=panel.w, height=panel.h;
    WD_REQUIRE(wd_valid_bitmap((unsigned)width,(unsigned)height) && (unsigned)fit<WD_FIT_COUNT,E_INVALIDARG);
    WdBlit blit=wd_viewport((int)w,(int)h,fit,canvas,panel);
    WdRect s = blit.source, t = blit.target;
    if (!t.w) {
        hr=wd_image_new(image,width,height,bg) ? S_OK : E_OUTOFMEMORY;
        goto cleanup;
    }
    if (s.w != (int)w || s.h != (int)h) {
        WICRect crop = {s.x,s.y,s.w,s.h};
        WD_TRY(IWICImagingFactory_CreateBitmapClipper(f,&clip));
        WD_TRY(IWICBitmapClipper_Initialize(clip,pixels,&crop));
        pixels = (IWICBitmapSource *)clip;
    }
    if (t.w != s.w || t.h != s.h) {
        WD_TRY(IWICImagingFactory_CreateBitmapScaler(f,&scaler));
        WD_TRY(IWICBitmapScaler_Initialize(scaler,pixels,t.w,t.h,WICBitmapInterpolationModeFant));
        pixels = (IWICBitmapSource *)scaler;
    }
    WD_TRY(IWICImagingFactory_CreateFormatConverter(f,&convert));
    WD_TRY(IWICFormatConverter_Initialize(convert,pixels,&GUID_WICPixelFormat32bppPBGRA,
                                         WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
    WD_REQUIRE(wd_image_new(image,width,height,bg),E_OUTOFMEMORY);
    WD_TRY(IWICFormatConverter_CopyPixels(convert,nullptr,width*4,4*((t.h-1)*width+t.w),
                                         (BYTE *)(image->pixels+t.y*width+t.x)));
    if (!jpeg) matte(image,t,bg);
cleanup:
    if (FAILED(hr)) wd_image_free(image);
    WD_RELEASE_COM(convert);
    WD_RELEASE_COM(scaler);
    WD_RELEASE_COM(clip);
    WD_RELEASE_COM(rot);
    WD_RELEASE_COM(frame);
    return hr;
}

// Check signatures before invoking WIC. The decoder must still confirm
// its container, frame count and bounded image dimensions.
static bool photo_header(const BYTE b[12])
{
    if ((b[0]==0xff && b[1]==0xd8 && b[2]==0xff) || !memcmp(b,"\211PNG\r\n\032\n",8) ||
        !memcmp(b,"BM",2) || !memcmp(b,"II*\0",4) || !memcmp(b,"MM\0*",4) ||
        (!memcmp(b,"RIFF",4) && !memcmp(b+8,"WEBP",4))) return true;
    if (memcmp(b+4,"ftyp",4)) return false;
    return !memcmp(b+8,"heic",4) || !memcmp(b+8,"heix",4) ||
           !memcmp(b+8,"mif1",4) || !memcmp(b+8,"avif",4);
}

static HRESULT read_image(HANDLE file,WdSource *src,WdImage *image,WdRect canvas,WdRect panel,
                          WdFit fit,COLORREF bg,bool thumbnail)
{
    HRESULT hr;
    IWICImagingFactory *f = nullptr;
    IWICBitmapDecoder *decoder = nullptr;
    BYTE header[12];
    DWORD read;
    WD_REQUIRE(SetFilePointer(file,0,nullptr,FILE_BEGIN) != INVALID_SET_FILE_POINTER,WD_E_FORMAT);
    WD_REQUIRE(ReadFile(file,header,sizeof(header),&read,nullptr) && read==sizeof(header) &&
               photo_header(header),WD_E_FORMAT);
    WD_REQUIRE(SetFilePointer(file,0,nullptr,FILE_BEGIN) != INVALID_SET_FILE_POINTER,WD_E_FORMAT);
    WD_TRY(factory(&f));
    WD_TRY(IWICImagingFactory_CreateDecoderFromFileHandle(f,(ULONG_PTR)file,&GUID_VendorMicrosoft,
                                                         WICDecodeMetadataCacheOnDemand,&decoder));
    hr = decode(f,decoder,src,image,canvas,panel,fit,bg,thumbnail);
cleanup:
    WD_RELEASE_COM(decoder);
    WD_RELEASE_COM(f);
    return hr;
}

HRESULT wd_image_read(HANDLE file,WdSource *src,WdImage *image,
                      int width,int height,WdFit fit,COLORREF bg,bool thumbnail)
{
    WdRect area={0,0,width,height};
    return read_image(file,src,image,area,area,fit,bg,thumbnail);
}

HRESULT wd_image_panel(HANDLE file,WdSource *src,WdImage *image,
                       WdRect canvas,WdRect panel,WdFit fit,COLORREF bg)
{
    return read_image(file,src,image,canvas,panel,fit,bg,false);
}

HRESULT wd_poster_read(const void *bytes, UINT size, WdImage *image)
{
    HRESULT hr;
    IWICImagingFactory *f = nullptr;
    IWICStream *stream = nullptr;
    IWICBitmapDecoder *decoder = nullptr;
    WD_REQUIRE(bytes && size && size<=WD_POSTER_BYTES,WD_E_FORMAT);
    WD_TRY(factory(&f));
    WD_TRY(IWICImagingFactory_CreateStream(f,&stream));
    WD_TRY(IWICStream_InitializeFromMemory(stream,(BYTE *)bytes,size));
    WD_TRY(IWICImagingFactory_CreateDecoderFromStream(f,(IStream *)stream,&GUID_VendorMicrosoft,
                                                     WICDecodeMetadataCacheOnDemand,&decoder));
    hr = decode(f,decoder,nullptr,image,(WdRect){},(WdRect){},WD_STRETCH,0,true);
cleanup:
    WD_RELEASE_COM(decoder);
    WD_RELEASE_COM(stream);
    WD_RELEASE_COM(f);
    return hr;
}

static HRESULT encode(const WdImage *im, const WCHAR *path, WdPoster *poster)
{
    HRESULT hr;
    IWICImagingFactory *f = nullptr;
    IWICStream *stream = nullptr;
    IWICBitmapEncoder *encoder = nullptr;
    IWICBitmapFrameEncode *frame = nullptr;
    IWICBitmap *bitmap = nullptr;
    IWICFormatConverter *converter = nullptr;
    WD_TRY(factory(&f));
    WD_TRY(IWICImagingFactory_CreateStream(f,&stream));
    if (poster) WD_TRY(IWICStream_InitializeFromMemory(stream,poster->bytes,sizeof(poster->bytes)));
    else WD_TRY(IWICStream_InitializeFromFilename(stream,path,GENERIC_WRITE));
    const GUID *format = poster ? &GUID_ContainerFormatJpeg : &GUID_ContainerFormatPng;
    WD_TRY(IWICImagingFactory_CreateEncoder(f,format,&GUID_VendorMicrosoft,&encoder));
    WD_TRY(IWICBitmapEncoder_Initialize(encoder,(IStream *)stream,WICBitmapEncoderNoCache));
    WD_TRY(IWICBitmapEncoder_CreateNewFrame(encoder,&frame,nullptr));
    WD_TRY(IWICBitmapFrameEncode_Initialize(frame,nullptr));
    WD_TRY(IWICBitmapFrameEncode_SetSize(frame,im->w,im->h));
    GUID pixel = GUID_WICPixelFormat24bppBGR;
    WD_TRY(IWICBitmapFrameEncode_SetPixelFormat(frame,&pixel));
    WD_TRY(IWICImagingFactory_CreateBitmapFromMemory(f,im->w,im->h,&GUID_WICPixelFormat32bppBGR,
                                                   im->w*4,im->w*im->h*4,(BYTE *)im->pixels,&bitmap));
    WD_TRY(IWICImagingFactory_CreateFormatConverter(f,&converter));
    WD_TRY(IWICFormatConverter_Initialize(converter,(IWICBitmapSource *)bitmap,&pixel,
        WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
    WD_TRY(IWICBitmapFrameEncode_WriteSource(frame,(IWICBitmapSource *)converter,nullptr));
    WD_TRY(IWICBitmapFrameEncode_Commit(frame));
    WD_TRY(IWICBitmapEncoder_Commit(encoder));
    if (poster) {
        ULARGE_INTEGER pos;
        LARGE_INTEGER zero = {};
        WD_TRY(IWICStream_Seek(stream,zero,STREAM_SEEK_CUR,&pos));
        WD_REQUIRE(pos.QuadPart>0 && pos.QuadPart<=sizeof(poster->bytes),WD_E_TOO_BIG);
        poster->size = (unsigned)pos.QuadPart;
    }
cleanup:
    WD_RELEASE_COM(converter);
    WD_RELEASE_COM(bitmap);
    WD_RELEASE_COM(frame);
    WD_RELEASE_COM(encoder);
    WD_RELEASE_COM(stream);
    WD_RELEASE_COM(f);
    return hr;
}

HRESULT wd_poster_write(const WdImage *image, WdPoster *poster)
{
    poster->size = 0;
    return encode(image,nullptr,poster);
}

HRESULT wd_image_save(const WdImage *image, const WCHAR *path)
{
    return encode(image,path,nullptr);
}
