#include "draw.h"
#include <d2d1.h>
#include <initguid.h>
#include <dwrite.h>
#include <stdlib.h>

// Direct2D owns the drawing resources only while the library window is open.
struct WdCanvas {
    ID2D1Factory *factory;
    IDWriteFactory *write;
    ID2D1DCRenderTarget *dc;
    HDC bound;
    RECT extent;
    ID2D1RenderTarget *target;
    ID2D1SolidColorBrush *brush;
    ID2D1Layer *layer;
    IDWriteTextFormat *font[3][44];
};

WdCanvas *wd_canvas(void)
{
    WdCanvas *c=calloc(1,sizeof(*c));
    if (!c) return nullptr;
    D2D1_RENDER_TARGET_PROPERTIES prop={
        .type=D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        .pixelFormat={DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE},
        .dpiX=96,.dpiY=96,.usage=D2D1_RENDER_TARGET_USAGE_NONE
    };
    D2D1_COLOR_F black={0,0,0,1};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,&IID_ID2D1Factory,
                                 nullptr,(void **)&c->factory)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,&IID_IDWriteFactory,(IUnknown **)&c->write)) ||
        FAILED(ID2D1Factory_CreateDCRenderTarget(c->factory,&prop,&c->dc))) goto fail;
    c->target=(ID2D1RenderTarget *)c->dc;
    if (FAILED(ID2D1RenderTarget_CreateSolidColorBrush(c->target,&black,nullptr,&c->brush)) ||
        FAILED(ID2D1RenderTarget_CreateLayer(c->target,nullptr,&c->layer))) goto fail;
    return c;
fail:
    wd_canvas_free(c);
    return nullptr;
}

void wd_canvas_free(WdCanvas *c)
{
    if (!c) return;
    for (size_t i=0;i<WD_LEN(c->font);i++)
        for (size_t j=0;j<WD_LEN(c->font[0]);j++)
            if (c->font[i][j]) IDWriteTextFormat_Release(c->font[i][j]);
    if (c->layer) ID2D1Layer_Release(c->layer);
    if (c->brush) ID2D1SolidColorBrush_Release(c->brush);
    if (c->dc) ID2D1DCRenderTarget_Release(c->dc);
    if (c->write) IDWriteFactory_Release(c->write);
    if (c->factory) ID2D1Factory_Release(c->factory);
    free(c);
}

static D2D1_COLOR_F rgb(unsigned color,float alpha)
{
    return (D2D1_COLOR_F){((color>>16)&255u)/255.f,((color>>8)&255u)/255.f,(color&255u)/255.f,alpha};
}

bool wd_begin(WdCanvas *c,HDC dc,RECT bounds,float scale,unsigned background)
{
    if (!dc) return false;
    // BeginPaint returns the same private DC for the library window.
    // Rebind after a resize or target change. Memory and common DCs
    // can reuse a handle for different bitmaps, so never cache those.
    if (dc!=c->bound || !EqualRect(&c->extent,&bounds)) {
        c->bound=nullptr;
        if (FAILED(ID2D1DCRenderTarget_BindDC(c->dc,dc,&bounds))) return false;
        HWND owner=WindowFromDC(dc);
        if (owner && (GetClassLongPtrW(owner,GCL_STYLE)&CS_OWNDC)) c->bound=dc;
        c->extent=bounds;
    }
    ID2D1RenderTarget_SetDpi(c->target,96*scale,96*scale);
    ID2D1RenderTarget_BeginDraw(c->target);
    ID2D1RenderTarget_SetTextAntialiasMode(c->target,D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    D2D1_COLOR_F color=rgb(background,1);
    ID2D1RenderTarget_Clear(c->target,&color);
    return true;
}

bool wd_end(WdCanvas *c)
{
    return SUCCEEDED(ID2D1RenderTarget_EndDraw(c->target,nullptr,nullptr));
}

static ID2D1Brush *ink(WdCanvas *c,unsigned color,float alpha)
{
    D2D1_COLOR_F brush=rgb(color,alpha);
    ID2D1SolidColorBrush_SetColor(c->brush,&brush);
    return (ID2D1Brush *)c->brush;
}

static D2D1_RECT_F rectangle(WdRect r)
{
    return (D2D1_RECT_F){r.x,r.y,r.x+r.w,r.y+r.h};
}

void wd_shade(WdCanvas *c,WdRect r,float radius,unsigned color,float opacity)
{
    if (r.w<=0 || r.h<=0) return;
    D2D1_ROUNDED_RECT box={rectangle(r),radius,radius};
    if (radius) ID2D1RenderTarget_FillRoundedRectangle(c->target,&box,ink(c,color,opacity));
    else ID2D1RenderTarget_FillRectangle(c->target,&box.rect,ink(c,color,opacity));
}

void wd_fill(WdCanvas *c,WdRect r,float radius,unsigned color)
{
    wd_shade(c,r,radius,color,1);
}

void wd_border(WdCanvas *c,WdRect r,float radius,unsigned color,float stroke)
{
    float inset=stroke*.5f;
    D2D1_ROUNDED_RECT box={{r.x+inset,r.y+inset,r.x+r.w-inset,r.y+r.h-inset},radius,radius};
    ID2D1RenderTarget_DrawRoundedRectangle(c->target,&box,ink(c,color,1),stroke,nullptr);
}

void wd_clip(WdCanvas *c,WdRect r)
{
    D2D1_RECT_F area=rectangle(r);
    ID2D1RenderTarget_PushAxisAlignedClip(c->target,&area,D2D1_ANTIALIAS_MODE_ALIASED);
}
void wd_unclip(WdCanvas *c)
{
    ID2D1RenderTarget_PopAxisAlignedClip(c->target);
}

static IDWriteTextFormat *format(WdCanvas *c,int size,WdWeight weight)
{
    if (size<1 || size>43) return nullptr;
    IDWriteTextFormat **slot=&c->font[weight][size];
    if (!*slot) {
        const WCHAR *name=weight==WD_SYMBOL ? L"Segoe Fluent Icons" : L"Segoe UI";
        DWRITE_FONT_WEIGHT bold=weight==WD_BOLD ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        if (FAILED(IDWriteFactory_CreateTextFormat(c->write,name,nullptr,bold,DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL,(float)size,L"ru-RU",slot))) return nullptr;
        IDWriteTextFormat_SetWordWrapping(*slot,DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteTextFormat_SetParagraphAlignment(*slot,DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (weight!=WD_SYMBOL) {
            IDWriteInlineObject *sign=nullptr;
            DWRITE_TRIMMING trimming={DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
            if (SUCCEEDED(IDWriteFactory_CreateEllipsisTrimmingSign(c->write,*slot,&sign))) {
                IDWriteTextFormat_SetTrimming(*slot,&trimming,sign);
                IDWriteInlineObject_Release(sign);
            }
        }
    }
    return *slot;
}

void wd_text(WdCanvas *c,WdRect r,const WCHAR *text,int size,WdWeight weight,WdAlign align,unsigned color)
{
    if (r.w<=0 || r.h<=0 || !text || !text[0]) return;
    IDWriteTextFormat *font=format(c,size,weight);
    if (!font) return;
    IDWriteTextFormat_SetTextAlignment(font,(DWRITE_TEXT_ALIGNMENT)align);
    D2D1_RECT_F box=rectangle(r);
    ID2D1RenderTarget_DrawText(c->target,text,(UINT32)wcslen(text),font,&box,ink(c,color,1),
                              D2D1_DRAW_TEXT_OPTIONS_CLIP,DWRITE_MEASURING_MODE_NATURAL);
}
void wd_glyph(WdCanvas *c,WdRect r,WCHAR symbol,int size,unsigned color)
{
    WCHAR text[2]={symbol,0};
    wd_text(c,r,text,size,WD_SYMBOL,WD_MIDDLE,color);
}

WdTexture *wd_texture(WdCanvas *c,const WdImage *im)
{
    ID2D1Bitmap *bitmap=nullptr;
    D2D1_BITMAP_PROPERTIES properties={{DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED},96,96};
    D2D1_SIZE_U size={im->w,im->h};
    if (im->pixels) ID2D1RenderTarget_CreateBitmap(c->target,size,im->pixels,im->w*4,&properties,&bitmap);
    return bitmap;
}
void wd_texture_free(WdTexture *texture)
{
    if (texture) ID2D1Bitmap_Release(texture);
}

void wd_blit(WdCanvas *c,WdTexture *tex,WdRect r,WdRect crop,float radius)
{
    if (!tex || r.w<=0 || r.h<=0) return;
    D2D1_RECT_F dest=rectangle(r),source=rectangle(crop);
    ID2D1RoundedRectangleGeometry *mask=nullptr;
    D2D1_ROUNDED_RECT shape={dest,radius,radius};
    if (radius && SUCCEEDED(ID2D1Factory_CreateRoundedRectangleGeometry(c->factory,&shape,&mask))) {
        D2D1_LAYER_PARAMETERS layer={.contentBounds=dest,.geometricMask=(ID2D1Geometry *)mask,
            .maskAntialiasMode=D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,.opacity=1};
        layer.maskTransform._11=1;
        layer.maskTransform._22=1;
        ID2D1RenderTarget_PushLayer(c->target,&layer,c->layer);
    }
    ID2D1RenderTarget_DrawBitmap(c->target,tex,&dest,1,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,&source);
    if (mask) {
        ID2D1RenderTarget_PopLayer(c->target);
        ID2D1RoundedRectangleGeometry_Release(mask);
    }
}
