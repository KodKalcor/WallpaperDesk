#pragma once
#include "win.h"

enum { WD_THUMB_W=480, WD_THUMB_H=320, WD_POSTER_BYTES=640*1024 };

typedef struct {
    int w, h;
    uint32_t *pixels;             // Top down, premultiplied BGRA.
} WdImage;

typedef struct {
    unsigned size;
    BYTE bytes[WD_POSTER_BYTES];
} WdPoster;

void wd_image_free(WdImage *image);
bool wd_image_new(WdImage *image, int w, int h, COLORREF background);
void wd_image_paint(HDC dc, const WdImage *image, WdRect dst, WdRect src);
HRESULT wd_image_read(HANDLE file, WdSource *src, WdImage *image,
                      int width, int height, WdFit fit, COLORREF bg, bool thumbnail);
HRESULT wd_image_panel(HANDLE file, WdSource *src, WdImage *image,
                       WdRect canvas, WdRect panel, WdFit fit, COLORREF bg);
HRESULT wd_poster_read(const void *bytes, UINT size, WdImage *image);
HRESULT wd_poster_write(const WdImage *image, WdPoster *poster);
HRESULT wd_image_save(const WdImage *image, const WCHAR *path);
HRESULT wd_source_file(WdSource *source, HANDLE *file);
