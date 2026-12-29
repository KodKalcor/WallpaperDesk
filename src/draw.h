#pragma once
#include "image.h"

typedef struct WdCanvas WdCanvas;
typedef struct ID2D1Bitmap WdTexture;
typedef enum { WD_LEFT, WD_RIGHT, WD_MIDDLE } WdAlign;
typedef enum { WD_NORMAL, WD_BOLD, WD_SYMBOL } WdWeight;
#define BOX(a,b,c,d) ((WdRect){(a),(b),(c),(d)})
#define WHITE 0xffffffu
#define BLACK 0x000000u

WdCanvas *wd_canvas(void);
void wd_canvas_free(WdCanvas *canvas);
bool wd_begin(WdCanvas *canvas, HDC dc, RECT bounds, float scale, unsigned color);
bool wd_end(WdCanvas *canvas);
void wd_fill(WdCanvas *c, WdRect r, float radius, unsigned color);
void wd_shade(WdCanvas *c, WdRect r, float radius, unsigned color, float alpha);
void wd_border(WdCanvas *c, WdRect r, float radius, unsigned color, float stroke);
void wd_clip(WdCanvas *c, WdRect r);
void wd_unclip(WdCanvas *c);
void wd_text(WdCanvas *c, WdRect r, const WCHAR *text, int size, WdWeight weight, WdAlign align, unsigned color);
void wd_glyph(WdCanvas *c, WdRect r, WCHAR symbol, int size, unsigned color);
WdTexture *wd_texture(WdCanvas *canvas, const WdImage *image);
void wd_texture_free(WdTexture *texture);
void wd_blit(WdCanvas *c, WdTexture *tex, WdRect r, WdRect crop, float radius);
