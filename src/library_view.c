#include "library.h"
#include <stdio.h>
#include <stdlib.h>

enum {
    STAR=0xe734, STARRED=0xe735, PLUS=0xe710, SEARCH=0xe721, DOWN=0xe70d, SORT=0xe8cb,
    GALLERY=0xe8b9, CHECK=0xe73e, GEAR=0xe713, MONITOR=0xe7f4, MORE=0xe712,
    PHOTO=0xeb9f, VIDEO=0xe714, PLAY=0xe768, PAUSE=0xe769, NEXT=0xe893, FULL=0xe740,
    CLOSE=0xe8bb, BACK=0xe72b, OPEN=0xe8e5, FOLDER=0xe8b7, SAVE=0xe74e,
    LEAF=0xe8be, GAME=0xe7fc, SLIDERS=0xe9e9, POWER=0xe7e8, DROP=0xe898,
    CIRCLE=0xe930, INFO=0xe946, FILTER=0xe71c, ARROW=0xe76c
};
static const WCHAR *sort_names[]={L"Сначала новые",L"По названию",L"Сначала старые"};
static const WCHAR *fit_names[]={L"Заполнить",L"Вписать",L"Растянуть",L"По центру"};

const WCHAR *wd_fit_name(WdFit mode)
{
    return (unsigned)mode<WD_LEN(fit_names) ? fit_names[mode] : fit_names[0];
}

static unsigned color(COLORREF c)
{
    return ((unsigned)GetRValue(c)<<16) | (GetGValue(c)<<8) | GetBValue(c);
}

void wd_palette(Library *ui)
{
    HIGHCONTRASTW hc={.cbSize=sizeof(hc)};
    bool contrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) &&
                  (hc.dwFlags&HCF_HIGHCONTRASTON);
    bool dark=ui->colors.dark;
    Palette p=dark ?
        (Palette){0x15181f,0x1d212a,0xf4f6fc,0xb0b9ca,0x97a4bb,0x353c49,0x272d38,0x313947,
                  0x5086ff,0x22385a,0x43d3ac,0xff8282,WHITE,true,false} :
        (Palette){0xf6f8fc,WHITE,0x142036,0x53637b,0x71819b,0xdfe5ef,0xf0f3f9,0xe9eff9,
                  0x2464ed,0xe6efff,0x128768,0xc83548,WHITE,false,false};
    if (contrast) {
        p.panel=p.soft=p.paper=p.hover=p.tint=color(GetSysColor(COLOR_WINDOW));
        p.ink=p.muted=p.faint=p.line=p.ok=p.danger=color(GetSysColor(COLOR_WINDOWTEXT));
        p.blue=color(GetSysColor(COLOR_HIGHLIGHT));
        p.on_blue=color(GetSysColor(COLOR_HIGHLIGHTTEXT));
        p.contrast=true;
    }
    ui->colors=p;
}

static WdRect inset(WdRect r,int width)
{
    return BOX(r.x+width,r.y+width,r.w-2*width,r.h-2*width);
}

const Action *wd_action(Library *ui,int id)
{
    for (int i=0;i<ui->action_count;i++) if (ui->actions[i].id==id) return &ui->actions[i];
    return nullptr;
}

static void action(Library *ui,int id,WdRect r,const WCHAR *name)
{
    if (ui->action_count>=UI_ACTIONS || r.w<=0 || r.h<=0) return;
    Action *a=&ui->actions[ui->action_count++];
    a->id=id;
    a->bounds=r;
    wcsncpy(a->name,name,WD_LEN(a->name)-1);
    a->name[WD_LEN(a->name)-1]=0;
}

static void icon(Library *ui,int id,WdRect r,int glyph,int size,const WCHAR *name,bool tint)
{
    Palette p=ui->colors;
    if (ui->hot==id || tint) wd_fill(ui->draw,r,8,tint ? p.tint : p.hover);
    wd_glyph(ui->draw,r,(WCHAR)glyph,size,tint ? p.blue : p.muted);
    action(ui,id,r,name);
}

static void button(Library *ui,int id,WdRect r,int glyph,const WCHAR *text,bool primary)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    bool hover=ui->hot==id;
    unsigned bg=primary ? p.blue : hover ? p.hover : p.panel;
    unsigned ink=primary ? p.on_blue : p.ink;
    wd_fill(c,r,9,bg);
    if (!primary) wd_border(c,r,9,p.line,1);
    if (primary && hover) wd_shade(c,r,9,BLACK,.08f);
    if (ui->down==id && hover) wd_shade(c,r,9,BLACK,.09f);
    if (glyph) {
        int pad=r.w>220 ? (r.w-167)/2 : 12;
        wd_glyph(c,BOX(r.x+pad,r.y,20,r.h),(WCHAR)glyph,16,ink);
        wd_text(c,BOX(r.x+pad+26,r.y,r.w-pad-32,r.h),text,14,WD_BOLD,WD_LEFT,ink);
    } else wd_text(c,r,text,14,WD_BOLD,WD_MIDDLE,ink);
    action(ui,id,r,text);
}

static void dropdown(Library *ui,int id,WdRect r,int glyph,const WCHAR *text)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    wd_fill(c,r,9,ui->hot==id ? p.hover : p.panel);
    wd_border(c,r,9,p.line,1);
    if (glyph) wd_glyph(c,BOX(r.x+10,r.y,22,r.h),(WCHAR)glyph,16,p.muted);
    int pad=glyph ? 39 : 13;
    wd_text(c,BOX(r.x+pad,r.y,r.w-pad-30,r.h),text,14,WD_NORMAL,WD_LEFT,p.ink);
    wd_glyph(c,BOX(r.x+r.w-29,r.y,21,r.h),DOWN,11,p.muted);
    action(ui,id,r,text);
}

static void navigation(Library *ui,int x,int w,int id,int glyph,const WCHAR *label,bool active)
{
    Palette p=ui->colors;
    WdRect r=BOX(x,9,w,42);
    if (ui->hot==id) wd_fill(ui->draw,r,8,p.soft);
    if (active) wd_fill(ui->draw,BOX(x+6,57,w-12,3),1,p.blue);
    unsigned ink=active ? p.blue : p.muted;
    wd_glyph(ui->draw,BOX(x+9,9,24,42),(WCHAR)glyph,17,ink);
    wd_text(ui->draw,BOX(x+39,9,w-44,42),label,14,WD_BOLD,WD_LEFT,ink);
    action(ui,id,r,label);
}

static void header(Library *ui)
{
    Palette p=ui->colors;
    WdCanvas *c=ui->draw;
    int w=ui->width;
    wd_fill(c,BOX(0,0,w,60),0,p.panel);
    wd_fill(c,BOX(0,59,w,1),0,p.line);
    wd_text(c,BOX(63,0,151,60),WD_ID,18,WD_BOLD,WD_LEFT,p.ink);
    int x=w<1120 ? 201 : 225;
    bool library=!ui->settings && !ui->playlists && !ui->layouts;
    if (w<1025) {
        icon(ui,UI_LIBRARY,BOX(204,12,35,36),GALLERY,19,L"Библиотека",library);
        icon(ui,UI_PLAYLISTS,BOX(w<550 ? 243 : 244,12,35,36),0xe8fd,18,L"Плейлисты",ui->playlists);
        icon(ui,UI_LAYOUTS,BOX(w<550 ? 281 : 284,12,35,36),MONITOR,18,L"Экраны",ui->layouts);
        icon(ui,UI_PREFS,BOX(w<550 ? 319 : 324,12,35,36),GEAR,18,L"Настройки",ui->settings);
    } else {
        navigation(ui,x,132,UI_LIBRARY,GALLERY,L"Библиотека",library);
        navigation(ui,x+136,130,UI_PLAYLISTS,0xe8fd,L"Плейлисты",ui->playlists);
        navigation(ui,x+269,111,UI_LAYOUTS,MONITOR,L"Экраны",ui->layouts);
        navigation(ui,x+383,130,UI_PREFS,GEAR,L"Настройки",ui->settings);
    }
    WdScreen *s=wd_screen(ui);
    WCHAR target[80];
    if (s && s->layout!=WD_SINGLE) swprintf(target,WD_LEN(target),w<1110 ? L"Экран %d" : L"Экран %d   ·   %ls",
        ui->index+1,ui_layout_name(s->layout));
    else if (s) swprintf(target,WD_LEN(target),w<1110 ? L"Экран %d" : L"Экран %d   ·   %d × %d",
        ui->index+1,s->bounds.w,s->bounds.h);
    else wcscpy(target,L"Нет экранов");
    int mw=w<1110 ? 135 : 226;
    if (w<673) icon(ui,UI_SCREEN,BOX(w-175,12,36,36),DOWN,12,target,false);
    else dropdown(ui,UI_SCREEN,BOX(w-161-mw,12,mw,36),MONITOR,target);
    const int ids[]={UI_MINIMIZE,UI_MAXIMIZE,UI_CLOSE};
    const WCHAR glyphs[]={0xe921,ui->maximized ? 0xe923 : 0xe922,0xe8bb};
    const WCHAR *names[]={L"Свернуть",ui->maximized ? L"Восстановить" : L"Развернуть",L"Закрыть"};
    for (int i=0;i<3;i++) {
        WdRect r=BOX(w-138+i*46,0,46,57);
        bool over=ui->hot==ids[i];
        if (over) wd_fill(c,r,0,i==2 ? 0xc42b1c : p.hover);
        wd_glyph(c,r,glyphs[i],11,over && i==2 ? WHITE : p.ink);
        action(ui,ids[i],r,names[i]);
    }
}

static void chip(Library *ui,int id,int x,int y,int w,int glyph,const WCHAR *name,bool selected)
{
    Palette p=ui->colors;
    WdRect r=BOX(x,y,w,33);
    if (selected || ui->hot==id) wd_fill(ui->draw,r,16,selected ? p.tint : p.hover);
    if (selected && p.contrast) wd_border(ui->draw,r,16,p.line,2);
    unsigned ink=selected ? p.blue : p.muted;
    if (glyph) {
        wd_glyph(ui->draw,BOX(x+9,y,20,33),(WCHAR)glyph,14,ink);
        wd_text(ui->draw,BOX(x+33,y,w-35,33),name,14,WD_BOLD,WD_LEFT,ink);
    } else wd_text(ui->draw,r,name,14,WD_BOLD,WD_MIDDLE,ink);
    action(ui,id,r,name);
}

static void toolbar(Library *ui,int width)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    int x=24;
    int add_w=width<605 ? 43 : 133;
    int add_x=width-add_w-x;
    int search_w=add_x-218;
    if (search_w>252) search_w=252;
    if (search_w<114) search_w=114;
    int sx=add_x-12-search_w;
    WCHAR count[32];
    swprintf(count,WD_LEN(count),L"%d",ui->count);
    wd_text(c,BOX(x,82,sx-x-4,40),L"Мои обои",25,WD_BOLD,WD_LEFT,p.ink);
    if (sx>201) {
        int pill=26+((int)wcslen(count)-1)*8;
        wd_fill(c,BOX(x+129,91,pill,24),12,p.hover);
        wd_text(c,BOX(x+129,91,pill,24),count,13,WD_BOLD,WD_MIDDLE,p.muted);
    }
    WdRect search=BOX(sx,83,search_w,39);
    wd_fill(c,search,9,p.panel);
    wd_border(c,search,9,GetFocus()==ui->edit ? p.blue : p.line,GetFocus()==ui->edit ? 2 : 1);
    wd_glyph(c,BOX(sx+7,83,24,39),SEARCH,16,p.faint);
    ui->search_box=BOX(sx+36,92,search_w-(ui->query[0] ? 69 : 45),22);
    if (!ui->query[0] && (GetFocus()!=ui->edit || ui->screenshot))
        wd_text(c,ui->search_box,L"Поиск обоев",14,WD_NORMAL,WD_LEFT,p.faint);
    if (ui->query[0]) icon(ui,UI_CLEAR_SEARCH,BOX(sx+search_w-33,88,28,29),CLOSE,11,L"Очистить поиск",false);
    action(ui,UI_SEARCH,search,L"Поиск обоев");
    if (add_w>43) button(ui,UI_ADD,BOX(add_x,83,add_w,39),PLUS,L"Добавить",true);
    else {
        wd_fill(c,BOX(add_x,83,add_w,39),9,p.blue);
        wd_glyph(c,BOX(add_x,83,add_w,39),PLUS,17,p.on_blue);
        action(ui,UI_ADD,BOX(add_x,83,add_w,39),L"Добавить файлы");
    }
    chip(ui,UI_ALL,x,141,56,0,L"Все",!ui->kind);
    chip(ui,UI_PHOTOS,x+61,141,67,0,L"Фото",ui->kind==1);
    chip(ui,UI_VIDEOS,x+132,141,73,0,L"Видео",ui->kind==2);
    wd_fill(c,BOX(x+218,148,1,19),0,p.line);
    chip(ui,UI_FAV_ONLY,x+232,141,127,ui->favorites ? STARRED : STAR,L"Избранное",ui->favorites);
    int sort_w=width>610 ? 175 : 35;
    int sort_x=width-x-sort_w;
    icon(ui,UI_ACCESS,BOX(sort_x-42,141,34,33),FILTER,15,L"Доступность файлов",ui->access!=0);
    if (sort_w==35) icon(ui,UI_SORT,BOX(sort_x,141,35,33),SORT,17,L"Сортировка",false);
    else {
        WdRect r=BOX(sort_x,141,sort_w,33);
        if (ui->hot==UI_SORT) wd_fill(c,r,8,p.hover);
        wd_glyph(c,BOX(sort_x+5,141,24,33),SORT,16,p.muted);
        wd_text(c,BOX(sort_x+34,141,124,33),sort_names[ui->order],14,WD_NORMAL,WD_LEFT,p.muted);
        wd_glyph(c,BOX(width-x-21,141,20,33),DOWN,11,p.muted);
        action(ui,UI_SORT,r,sort_names[ui->order]);
    }
}

static void picture(Library *ui,int64_t id,WdRect r,int radius)
{
    Poster *poster=wd_cached(ui,id);
    if (!poster || !poster->texture) {
        wd_fill(ui->draw,r,(float)radius,ui->colors.soft);
        wd_glyph(ui->draw,r,PHOTO,17,ui->colors.faint);
        return;
    }
    WdBlit size=wd_fit(poster->w,poster->h,r.w,r.h,WD_COVER);
    wd_blit(ui->draw,poster->texture,r,size.source,(float)radius);
}

static WdRect clipped(WdRect r,WdRect bounds)
{
    if (r.y<bounds.y) { r.h-=bounds.y-r.y; r.y=bounds.y; }
    if (r.y+r.h>bounds.y+bounds.h) r.h=bounds.y+bounds.h-r.y;
    return r;
}

static void tile(Library *ui,WdRect card,int pos)
{
    Palette p=ui->colors;
    WdCanvas *c=ui->draw;
    WdItem *v=ui->visible[pos];
    WdScreen *s=wd_screen(ui);
    bool set=s && s->asset.id==v->id;
    bool selected=pos==ui->active;
    bool hot=ui->hot==UI_TILE+pos || ui->hot==UI_STAR+pos;
    int x=card.x,y=card.y,w=card.w,h=card.h;
    wd_fill(c,BOX(x,y+2,w,h),13,p.soft);
    wd_fill(c,card,13,p.panel);
    WdRect image=BOX(x+5,y+5,w-10,h-55);
    picture(ui,v->id,image,9);
    wd_border(c,card,13,selected ? p.blue : hot ? p.faint : p.line,selected ? 2 : 1);
    WCHAR title[WD_TITLE];
    wd_title(v,title);
    wd_text(c,BOX(x+14,y+h-48,w-54,44),title,15,WD_BOLD,WD_LEFT,p.ink);
    unsigned star=v->favorite ? 0xf3a107 : p.faint;
    WdRect fav=BOX(x+w-42,y+h-43,34,34);
    if (ui->hot==UI_STAR+pos) wd_fill(c,fav,8,p.soft);
    wd_glyph(c,fav,v->favorite ? STARRED : STAR,16,star);
    if (v->kind==WD_VIDEO) {
        WCHAR duration[32];
        int sec=(int)((v->duration+WD_SECOND/2)/WD_SECOND);
        swprintf(duration,WD_LEN(duration),L"%d:%02d",sec/60,sec%60);
        WdRect stamp=BOX(x+14,image.y+image.h-33,62,24);
        wd_shade(c,stamp,6,0x051022,.74f);
        wd_glyph(c,BOX(stamp.x+4,stamp.y,18,24),PLAY,11,WHITE);
        wd_text(c,BOX(stamp.x+24,stamp.y,36,24),duration,12,WD_BOLD,WD_LEFT,WHITE);
    }
    if (set || v->missing) {
        WCHAR badge[32];
        if (v->missing) wcscpy(badge,L"Файл недоступен");
        else swprintf(badge,WD_LEN(badge),L"Экран %d",ui->index+1);
        WdRect pill=BOX(x+14,y+14,v->missing ? 134 : 84,24);
        wd_fill(c,pill,7,v->missing ? p.danger : p.blue);
        wd_glyph(c,BOX(pill.x+6,pill.y,18,24),v->missing ? INFO : CHECK,12,WHITE);
        wd_text(c,BOX(pill.x+27,pill.y,pill.w-30,24),badge,12,WD_BOLD,WD_LEFT,WHITE);
    }
    action(ui,UI_TILE+pos,clipped(card,ui->grid),title);
    action(ui,UI_STAR+pos,clipped(fav,ui->grid),v->favorite ? L"Убрать из избранного" : L"В избранное");
}

static void scroll_bar(Library *ui,int end,int from,int height,int max,int value)
{
    if (max<=0) return;
    int h=height*height/(height+max);
    if (h<34) h=34;
    int y=from+(height-h)*value/max;
    ui->thumb=BOX(end-12,y,12,h);
    wd_fill(ui->draw,BOX(end-8,y,4,h),2,ui->dragging ? ui->colors.blue : ui->colors.line);
}

static void empty(Library *ui,WdRect r)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    bool blank=ui->library.count==0;
    int x=r.x+r.w/2,y=r.y+r.h/2-20;
    wd_fill(c,BOX(x-36,y-84,72,72),23,p.tint);
    wd_glyph(c,BOX(x-36,y-84,72,72),blank ? PHOTO : SEARCH,32,p.blue);
    const WCHAR *headline=blank ? L"Перетащите фото или видео" : L"Здесь пока пусто";
    if (!ui->ready) headline=L"Загрузка библиотеки…";
    wd_text(c,BOX(r.x,y,r.w,40),headline,21,WD_BOLD,WD_MIDDLE,p.ink);
    if (!ui->ready) return;
    wd_text(c,BOX(r.x,y+40,r.w,26),blank ? L"Например, JPEG, PNG, WebP или MP4" :
            L"Измените запрос или выберите другой фильтр",14,WD_NORMAL,WD_MIDDLE,p.muted);
    button(ui,blank ? UI_PICK : UI_RESET,BOX(x-95,y+86,190,40),0,
           blank ? L"Выбрать файлы" : L"Сбросить фильтры",true);
}

static void grid(Library *ui,int width,int bottom)
{
    WdRect r=BOX(24,192,width-48,bottom-192);
    ui->grid=r;
    int columns=(r.w+16)/221;
    if (columns<2) columns=2;
    if (columns>6) columns=6;
    int w=(r.w+16)/columns-16;
    int h=(w-10)*9/16+55;
    int row=h+16;
    ui->columns=columns;
    ui->row_height=row;
    int rows=(ui->count+columns-1)/columns;
    int max=rows*row-r.h+4;
    ui->maximum=max>0 ? max : 0;
    if (ui->scroll>ui->maximum) ui->scroll=ui->maximum;
    if (ui->scroll<0) ui->scroll=0;
    if (!ui->count) { empty(ui,r); return; }
    wd_clip(ui->draw,r);
    for (int i=ui->scroll/row;i<rows;i++) {
        int top=r.y+i*row-ui->scroll;
        if (top>=bottom) break;
        for (int col=0;col<columns && i*columns+col<ui->count;col++) {
            int left=r.x+(r.w+16)*col/columns;
            int right=r.x+(r.w+16)*(col+1)/columns-16;
            tile(ui,BOX(left,top,right-left,h),i*columns+col);
        }
    }
    wd_unclip(ui->draw);
    scroll_bar(ui,width,r.y,r.h-10,ui->maximum,ui->scroll);
}

static void preview(Library *ui,WdRect r,WdItem *v,WdScreen *s)
{
    WdCanvas *c=ui->draw;
    wd_fill(c,r,11,color(ui->matte));
    Poster *poster=wd_cached(ui,v->id);
    if (poster && poster->texture && s && v->width && v->height && s->bounds.w && s->bounds.h) {
        WdBlit b=wd_fit(v->width,v->height,s->bounds.w,s->bounds.h,ui->fit);
        WdRect crop=BOX(MulDiv(b.source.x,poster->w,v->width),MulDiv(b.source.y,poster->h,v->height),
            MulDiv(b.source.w,poster->w,v->width),MulDiv(b.source.h,poster->h,v->height));
        WdRect dest=BOX(r.x+MulDiv(b.target.x,r.w,s->bounds.w),r.y+MulDiv(b.target.y,r.h,s->bounds.h),
            MulDiv(b.target.w,r.w,s->bounds.w),MulDiv(b.target.h,r.h,s->bounds.h));
        wd_blit(c,poster->texture,dest,crop,dest.w==r.w && dest.h==r.h ? 11 : 0);
    }
    WdRect zoom=BOX(r.x+r.w-40,r.y+r.h-40,31,31);
    wd_shade(c,zoom,8,BLACK,ui->hot==UI_PREVIEW ? .82f : .52f);
    wd_glyph(c,zoom,FULL,14,WHITE);
    action(ui,UI_PREVIEW,r,L"Увеличить предпросмотр");
}

static void scale_link(Library *ui,WdRect link,bool restore)
{
    Palette p=ui->colors;
    int id=restore ? UI_LIST_RESTORE : UI_SCALE;
    const WCHAR *label=restore ? L"Вернуть исходник" : L"Апскейл видео";
    wd_fill(ui->draw,link,7,ui->hot==id ? p.hover : p.tint);
    wd_glyph(ui->draw,BOX(link.x+10,link.y,20,link.h),restore ? 0xe7a7 : FULL,13,p.blue);
    wd_text(ui->draw,BOX(link.x+35,link.y,link.w-36,link.h),label,13,WD_BOLD,WD_LEFT,p.blue);
    action(ui,id,link,label);
}

static void inspector(Library *ui,int left,int bottom)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    WdScreen *s=wd_screen(ui);
    WdItem *v=wd_selected(ui);
    int panel=ui->width-left, x=left+23, w=panel-46;
    wd_fill(c,BOX(left,60,panel,bottom-60),0,p.panel);
    wd_fill(c,BOX(left,60,1,bottom-60),0,p.line);
    if (!v) {
        wd_text(c,BOX(x,80,w,38),L"Предпросмотр",19,WD_BOLD,WD_LEFT,p.ink);
        wd_fill(c,BOX(x,136,w,w*9/16),11,p.soft);
        wd_glyph(c,BOX(x,136,w,w*9/16),MONITOR,40,p.faint);
        wd_text(c,BOX(x,150+w*9/16,w,30),L"Выберите обои в библиотеке",14,WD_NORMAL,WD_MIDDLE,p.muted);
        if (!ui->library.count) button(ui,UI_EXAMPLES,BOX(x,bottom-69,w,40),0,L"Добавить примеры",false);
        if (s && s->asset.id)
            button(ui,UI_CLEAR,BOX(x,bottom-120,w,40),0,L"Снять обои с экрана",false);
        return;
    }
    int start=79;
    if (ui->compact) {
        icon(ui,UI_BACK,BOX(x,77,32,34),BACK,17,L"К библиотеке",false);
    }
    WCHAR title[WD_TITLE],meta[128];
    wd_title(v,title);
    int gap=ui->compact ? 40 : 0;
    wd_text(c,BOX(x+gap,start,w-42-gap,32),title,21,WD_BOLD,WD_LEFT,p.ink);
    icon(ui,UI_MORE,BOX(x+w-33,start,33,32),MORE,18,L"Действия с файлом",false);
    if (v->kind==WD_VIDEO)
        swprintf(meta,WD_LEN(meta),L"%ls   ·   %d × %d   ·   %d кадр/с",wd_file_label(v->path),v->width,v->height,
                 (v->fps1000+500)/1000);
    else swprintf(meta,WD_LEN(meta),L"%ls   ·   %d × %d   ·   %.1f МБ",
          wd_file_label(v->path),v->width,v->height,v->stamp.bytes/1048576.);
    wd_text(c,BOX(x+gap,start+33,w-gap,25),v->missing ? L"Файл недоступен" : meta,13,
            WD_NORMAL,WD_LEFT,v->missing ? p.danger : p.muted);
    int pw=w,ph=s && s->bounds.w ? MulDiv(pw,s->bounds.h,s->bounds.w) : w*9/16;
    int max_h=bottom-412;
    if (max_h<54) max_h=54;
    if (max_h>243) max_h=243;
    if (ph>max_h) { pw=MulDiv(pw,max_h,ph); ph=max_h; }
    int py=bottom<530 ? 137 : 149;
    preview(ui,BOX(x+(w-pw)/2,py,pw,ph),v,s);
    int y=py+ph+(bottom<530 ? 8 : 20);
    wd_text(c,BOX(x,y,w,23),L"Масштаб",14,WD_BOLD,WD_LEFT,p.ink);
    if (v->kind==WD_VIDEO && !v->missing) scale_link(ui,BOX(x+w-140,y-3,140,28),false);
    dropdown(ui,UI_MODE,BOX(x,y+30,w,39),0,wd_fit_name(ui->fit));
    y+=80;
    wd_text(c,BOX(x,y,w-100,34),L"Цвет полей",14,WD_NORMAL,WD_LEFT,p.muted);
    WdRect swatch=BOX(x+w-91,y,91,34);
    wd_fill(c,swatch,8,ui->hot==UI_MATTE ? p.hover : p.panel);
    wd_border(c,swatch,8,p.line,1);
    wd_fill(c,BOX(x+w-81,y+8,45,18),4,color(ui->matte));
    wd_border(c,BOX(x+w-81,y+8,45,18),4,p.line,1);
    wd_glyph(c,BOX(x+w-31,y,23,34),DOWN,11,p.muted);
    action(ui,UI_MATTE,swatch,L"Выбрать цвет полей");
    if (s && s->pending && bottom-y>197) {
        wd_text(c,BOX(x,y+46,w,23),s->reason==WD_STARTING ? L"Подготовка кадра…" :
            L"Ожидает возобновления",13,WD_NORMAL,WD_LEFT,p.muted);
    }
    WCHAR apply[80];
    bool group=s && s->layout!=WD_SINGLE;
    if (group) wcscpy(apply,L"Применить к группе");
    else swprintf(apply,WD_LEN(apply),L"Применить к экрану %d",ui->index+1);
    bool pending=s && s->pending==v->id;
    if (v->missing) button(ui,UI_RELINK,BOX(x,bottom-116,w,44),0,L"Указать файл",true);
    else if (pending) button(ui,UI_CANCEL,BOX(x,bottom-116,w,44),0,L"Отменить смену",true);
    else if (s && s->available) button(ui,UI_APPLY,BOX(x,bottom-116,w,44),0,apply,true);
    else wd_text(c,BOX(x,bottom-116,w,44),L"Подключите монитор",14,WD_BOLD,WD_MIDDLE,p.danger);
    if (s && s->asset.id) button(ui,UI_CLEAR,BOX(x,bottom-61,w,40),0,group ? L"Снять обои с группы" : L"Снять обои с экрана",false);
    else button(ui,UI_FAVORITE,BOX(x,bottom-61,w,40),0,v->favorite ? L"Убрать из избранного" :
                L"Добавить в избранное",false);
}

static void toggle(Library *ui,WdRect r,int id,const WCHAR *title,bool value,int glyph)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    if (ui->hot==id) wd_fill(c,inset(r,3),9,p.soft);
    wd_glyph(c,BOX(r.x+16,r.y,26,r.h),(WCHAR)glyph,17,p.muted);
    wd_text(c,BOX(r.x+54,r.y,r.w-136,r.h),title,15,WD_NORMAL,WD_LEFT,p.ink);
    WdRect track=BOX(r.x+r.w-64,r.y+(r.h-24)/2,44,24);
    wd_fill(c,track,12,value ? p.blue : p.line);
    wd_fill(c,BOX(track.x+(value ? 23 : 3),track.y+3,18,18),9,value ? p.on_blue : p.panel);
    WCHAR accessible[160];
    swprintf(accessible,WD_LEN(accessible),L"%ls, %ls",title,value ? L"включено" : L"выключено");
    action(ui,id,r,accessible);
}

static int settings_navigation(Library *ui,int bottom,bool side)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    bool available=ui->status.update.state==WD_UP_OFFER || ui->status.update.state==WD_UP_READY;
    if (!side) {
        int x=(ui->width-470)/2;
        chip(ui,UI_GENERAL,x,72,132,GEAR,L"Основные",ui->settings_page==UI_GENERAL);
        chip(ui,UI_UPDATES,x+138,72,154,0xe72c,L"Обновления",ui->settings_page==UI_UPDATES);
        chip(ui,UI_INFO,x+298,72,164,INFO,L"О программе",ui->settings_page==UI_INFO);
        if (available) wd_fill(c,BOX(x+282,75,7,7),4,p.ok);
        wd_fill(c,BOX(0,115,ui->width,1),0,p.line);
        return 116;
    }
    wd_fill(c,BOX(0,60,216,bottom-60),0,p.panel);
    wd_fill(c,BOX(215,60,1,bottom-60),0,p.line);
    wd_text(c,BOX(23,78,180,38),L"Настройки",20,WD_BOLD,WD_LEFT,p.ink);
    const int ids[]={UI_GENERAL,UI_RULES,UI_KEYS,UI_UPDATES,UI_INFO};
    const int symbols[]={GEAR,SLIDERS,0xe765,0xe72c,INFO};
    const WCHAR *labels[]={L"Основные",L"Правила приложений",L"Горячие клавиши",L"Обновления",L"О программе"};
    for (int i=0;i<5;i++) {
        int y=134+i*48+(i>=3 ? 22 : 0);
        WdRect r=BOX(10,y,195,43);
        bool selected=ui->settings_page==ids[i];
        if (selected || ui->hot==ids[i]) wd_fill(c,r,9,selected ? p.tint : p.hover);
        unsigned ink=selected ? p.blue : p.ink;
        wd_glyph(c,BOX(19,y,24,43),(WCHAR)symbols[i],16,selected ? p.blue : p.muted);
        wd_text(c,BOX(50,y,154,43),labels[i],i==1 ? 13 : 14,selected ? WD_BOLD : WD_NORMAL,WD_LEFT,ink);
        if (i==3 && available) wd_fill(c,BOX(185,y+18,7,7),4,p.ok);
        if (i==2 && ui->status.key_conflicts) wd_fill(c,BOX(185,y+18,7,7),4,p.danger);
        action(ui,ids[i],r,labels[i]);
    }
    wd_fill(c,BOX(22,285,171,1),0,p.line);
    wd_text(c,BOX(22,bottom-51,180,32),WD_PRODUCT,13,WD_NORMAL,WD_LEFT,p.faint);
    return 60;
}

static void about_view(Library *ui,int x,int y,int width)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    wd_text(c,BOX(x,y,width,40),L"О программе",26,WD_BOLD,WD_LEFT,p.ink);
    y+=57;
    wd_fill(c,BOX(x,y,width,116),14,p.panel);
    wd_border(c,BOX(x,y,width,116),14,p.line,1);
    ui->about_icon=BOX(x+20,y+20,76,76);
    wd_text(c,BOX(x+114,y+18,width-137,42),WD_ID,24,WD_BOLD,WD_LEFT,p.ink);
    wd_text(c,BOX(x+114,y+62,width-137,30),L"Версия " WD_WIDEN(WD_VERSION) L"   ·   Windows "
            WD_WIDEN(WD_ARCH),15,WD_NORMAL,WD_LEFT,p.muted);
    y+=134;
    const WCHAR *names[]={L"Разработчик",L"Издатель",L"Исходный код",L"Лицензия"};
    const WCHAR *values[]={L"KodKalcor",L"VARNETH INTERACTIVE",L"KodKalcor / WallpaperDesk",L"MIT"};
    const int ids[]={UI_AUTHOR,UI_PUBLISHER,UI_PROJECT,UI_LICENSE};
    wd_fill(c,BOX(x,y,width,232),12,p.panel);
    wd_border(c,BOX(x,y,width,232),12,p.line,1);
    for (int i=0;i<4;i++,y+=58) {
        WdRect row=BOX(x+2,y+2,width-4,54);
        if (ui->hot==ids[i]) wd_fill(c,row,9,p.hover);
        if (i) wd_fill(c,BOX(x+18,y,width-36,1),0,p.line);
        wd_text(c,BOX(x+20,y,146,58),names[i],15,WD_NORMAL,WD_LEFT,p.ink);
        wd_text(c,BOX(x+170,y,width-221,58),values[i],15,WD_BOLD,WD_RIGHT,p.blue);
        wd_glyph(c,BOX(x+width-39,y,20,58),0xe8a7,14,p.blue);
        action(ui,ids[i],row,values[i]);
    }
    y+=19;
    button(ui,UI_KEY_HELP,BOX(x,y,212,41),0xe765,L"Клавиши управления",false);
    button(ui,UI_LINK_UPDATES,BOX(x+width-227,y,227,41),0,L"Перейти к обновлениям",true);
    wd_text(c,BOX(x,y+53,width,28),L"© 2026 KodKalcor",13,WD_NORMAL,WD_LEFT,p.muted);
}

static void update_view(Library *ui,int x,int y,int width)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    WdUpgradeView v=ui->status.update;
    WdUpdateMode choice=ui->update_edit ? ui->update_choice : ui->status.prefs.updates;
    bool small=width<650;
    wd_text(c,BOX(x,y,width-185,40),L"Обновления",26,WD_BOLD,WD_LEFT,p.ink);
    wd_text(c,BOX(x+width-185,y,185,40),L"Версия " WD_WIDEN(WD_VERSION) L"   ·   "
            WD_WIDEN(WD_ARCH),14,WD_NORMAL,WD_RIGHT,p.muted);
    y+=54;
    const WdUpdateMode modes[]={WD_UPDATE_AUTO,WD_UPDATE_ASK,WD_UPDATE_MANUAL};
    const WCHAR *names[]={L"Устанавливать автоматически",L"Спрашивать перед скачиванием и установкой",
                          L"Только вручную"};
    const WCHAR *hints[]={small ? L"Установка после закрытия библиотеки." :
        L"После закрытия библиотеки программа обновится и запустится снова.",
        small ? L"Показывать версию и размер файла перед загрузкой." :
        L"Показывать версию и размер файла. Установку нужно подтвердить отдельно.",
        L"Проверять версии только по кнопке «Проверить сейчас»."};
    wd_fill(c,BOX(x,y,width,228),13,p.panel);
    wd_border(c,BOX(x,y,width,228),13,p.line,1);
    for (int i=0;i<3;i++,y+=76) {
        int id=UI_UPDATE_MODE+modes[i];
        bool active=choice==modes[i];
        WdRect row=BOX(x+2,y+2,width-4,72);
        if (ui->hot==id) wd_fill(c,row,10,p.hover);
        if (i) wd_fill(c,BOX(x+18,y,width-36,1),0,p.line);
        WdRect dot=BOX(x+20,y+27,21,21);
        if (active) {
            wd_fill(c,dot,11,p.blue);
            wd_fill(c,inset(dot,6),5,p.on_blue);
        } else wd_border(c,dot,11,p.faint,1.5f);
        wd_text(c,BOX(x+57,y+10,width-70,29),names[i],small ? 14 : 15,WD_BOLD,WD_LEFT,p.ink);
        wd_text(c,BOX(x+57,y+39,width-69,25),hints[i],13,WD_NORMAL,WD_LEFT,p.muted);
        action(ui,id,row,names[i]);
    }
    y+=11;
    wd_text(c,BOX(x+2,y,width-4,29),choice==WD_UPDATE_MANUAL ? L"Фоновые проверки отключены." :
        small ? L"Проверка на GitHub при запуске и каждые 6 часов." :
        L"WallpaperDesk проверяет релизы на GitHub при запуске и каждые 6 часов.",
        13,WD_NORMAL,WD_LEFT,p.muted);
    y+=44;
    bool offer=v.state==WD_UP_OFFER,ready=v.state==WD_UP_READY;
    bool busy=v.state==WD_UP_CHECKING || v.state==WD_UP_LOADING || v.state==WD_UP_INSTALLING;
    bool error=v.state>=WD_UP_NETWORK && v.state<=WD_UP_FAILED;
    const WCHAR *messages[]={L"Проверка обновлений",L"Проверяем GitHub…",L"Установлена последняя версия",
        L"Доступно обновление",L"Скачиваем обновление…",L"Готово к установке",L"Подготовка к перезапуску…",
        L"Не удалось проверить релиз",L"Проверка подлинности не пройдена",L"Не удалось сохранить пакет",
        L"Нет пакета для этой системы",L"Не удалось обновить приложение",L"Обновление установлено"};
    static_assert(WD_LEN(messages)==WD_UP_COUNT);
    int h=small ? 145 : 103;
    wd_fill(c,BOX(x,y,width,h),13,p.panel);
    wd_border(c,BOX(x,y,width,h),13,p.line,1);
    int space=small ? width-75 : width-295;
    unsigned ink=error ? p.danger : v.state==WD_UP_CURRENT || v.state==WD_UP_DONE ? p.ok : p.blue;
    int start=y+(small ? 10 : 20);
    wd_glyph(c,BOX(x+17,start+3,28,54),error ? 0xe7ba : v.state==WD_UP_CURRENT || ready ?
             0xe73e : 0xe72c,21,ink);
    wd_text(c,BOX(x+57,start,space,30),messages[v.state],15,WD_BOLD,WD_LEFT,p.ink);
    WCHAR info[160]=L"Проверок пока не было.";
    if (offer || ready || v.state==WD_UP_LOADING || v.state==WD_UP_INSTALLING)
        swprintf(info,WD_LEN(info),L"Версия %hs   ·   %ls   ·   %.1f МБ",v.version,
                 v.portable ? L"ZIP" : L"MSI",v.size/1048576.);
    else if (error) wcscpy(info,v.state==WD_UP_NETWORK ? L"Проверьте соединение и повторите попытку." :
        v.state==WD_UP_UNTRUSTED ? L"Установка заблокирована." : L"Проверьте журнал выпусков на GitHub.");
    else if (busy) wcscpy(info,L"Проверяем подпись списка пакетов.");
    else if (v.checked) {
        FILETIME utc={.dwLowDateTime=(DWORD)v.checked,.dwHighDateTime=(DWORD)(v.checked>>32)},local;
        SYSTEMTIME t;
        if (FileTimeToLocalFileTime(&utc,&local) && FileTimeToSystemTime(&local,&t))
            swprintf(info,WD_LEN(info),L"Проверено %02u.%02u.%04u в %02u:%02u",
                     t.wDay,t.wMonth,t.wYear,t.wHour,t.wMinute);
    } else if (v.state==WD_UP_DONE) wcscpy(info,WD_PRODUCT);
    wd_text(c,BOX(x+57,start+31,space,26),info,13,WD_NORMAL,WD_LEFT,p.muted);
    if (!busy) {
        int edge=x+width-18;
        int line=y+(small ? 86 : 31);
        if (offer || ready) {
            int w=ready ? 137 : 113;
            button(ui,UI_LATER,BOX(edge-w-89,line,81,41),0,L"Позже",false);
            button(ui,ready ? UI_INSTALL : UI_DOWNLOAD,BOX(edge-w,line,w,41),0,
                   ready ? L"Установить" : L"Скачать",true);
        } else button(ui,UI_CHECK_UPDATE,BOX(edge-191,line,191,41),0xe72c,L"Проверить сейчас",true);
    }
    y+=h+18;
    button(ui,UI_HISTORY,BOX(x,y,176,40),0xe8a7,L"Все выпуски",false);
    if (ui->update_edit) {
        button(ui,UI_UPDATE_RESET,BOX(x+width-253,y,111,40),0,L"Отмена",false);
        button(ui,UI_UPDATE_SAVE,BOX(x+width-131,y,131,40),0,L"Применить",true);
    }
}

static void settings_view(Library *ui,int bottom)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    WdSettings options=ui->status.prefs;
    bool side=ui->width>=1025;
    int top=settings_navigation(ui,bottom,side);
    int available=ui->width-(side ? 216 : 0);
    int width=available>928 ? 880 : available-48;
    bool small=width<732;
    int x=ui->width-(available+width)/2;
    int area=bottom-top;
    int height=ui->settings_page==UI_INFO ? 553 :
        ui->settings_page==UI_UPDATES ? (width<650 ? 583 : 543) :
        small ? 1205 : 1091;
    int max=height-area;
    if (max<0) max=0;
    ui->settings_max=max;
    if (ui->settings_scroll>max) ui->settings_scroll=max;
    if (ui->settings_scroll<0) ui->settings_scroll=0;
    int y=top+15-ui->settings_scroll;
    int initial=ui->action_count;
    wd_clip(c,BOX(0,top,ui->width,area));
    if (ui->settings_page==UI_INFO) { about_view(ui,x,y,width); goto finish; }
    if (ui->settings_page==UI_UPDATES) { update_view(ui,x,y,width); goto finish; }
    wd_text(c,BOX(x,y,176,40),L"Основные",26,WD_BOLD,WD_LEFT,p.ink);
    if (!side) {
        int keys_w=small ? 106 : 185,rules_w=small ? 113 : 199;
        button(ui,UI_RULES,BOX(x+width-keys_w-10-rules_w,y,rules_w,38),small ? 0 : SLIDERS,
               small ? L"Правила" : L"Правила приложений",false);
        button(ui,UI_KEYS,BOX(x+width-keys_w,y,keys_w,38),small ? 0 : 0xe765,
               small ? L"Клавиши" : L"Горячие клавиши",false);
        if (ui->status.key_conflicts) wd_fill(c,BOX(x+width-12,y+5,7,7),4,p.danger);
    } else wd_text(c,BOX(x+width-197,y,197,40),L"Windows " WD_WIDEN(WD_ARCH),14,WD_NORMAL,WD_RIGHT,p.muted);
    y+=50;
    wd_text(c,BOX(x,y,width,25),L"Профиль производительности",16,WD_BOLD,WD_LEFT,p.ink);
    y+=37;
    const WCHAR *modes[]={L"Баланс",L"Экономия",L"Игра",L"Свой"};
    const WCHAR *description[]={L"Повседневная работа",L"15 FPS, быстрая выгрузка",L"Стоп при полном экране",L"Свои параметры"};
    const int icons[]={POWER,LEAF,GAME,SLIDERS};
    int cols=small ? 2 : 4;
    for (int i=0;i<4;i++) {
        int left=x+(width+12)*(i%cols)/cols;
        WdRect r=BOX(left,y+106*(i/cols),(width+12)/cols-12,96);
        bool active=(int)options.preset==i;
        wd_fill(c,r,12,active ? p.tint : (ui->hot==UI_PRESET+i ? p.hover : p.panel));
        wd_border(c,r,12,active ? p.blue : p.line,active ? 2 : 1);
        wd_glyph(c,BOX(left+11,r.y+12,27,34),(WCHAR)icons[i],19,active ? p.blue : p.muted);
        wd_text(c,BOX(left+44,r.y+12,r.w-72,34),modes[i],16,WD_BOLD,WD_LEFT,active ? p.blue : p.ink);
        if (active) wd_glyph(c,BOX(left+r.w-34,r.y+12,24,34),CHECK,15,p.blue);
        wd_text(c,BOX(left+15,r.y+50,r.w-23,27),description[i],13,WD_NORMAL,WD_LEFT,p.muted);
        action(ui,UI_PRESET+i,r,modes[i]);
    }
    y+=small ? 221 : 108;
    WdRect block=BOX(x,y,width,354);
    wd_fill(c,block,12,p.panel);
    wd_border(c,block,12,p.line,1);
    wd_glyph(c,BOX(x+16,y,26,60),MONITOR,17,p.muted);
    wd_text(c,BOX(x+54,y,width-295,60),small ? L"Предел FPS" : L"Предел частоты кадров",15,WD_NORMAL,WD_LEFT,p.ink);
    const int rates[]={15,24,30,60};
    int sx=x+width-236;
    wd_fill(c,BOX(sx,y+12,216,36),9,p.soft);
    for (int i=0;i<4;i++) {
        WdRect r=BOX(sx+3+i*53,y+15,51,30);
        bool chosen=wd_limit(options)==rates[i];
        if (chosen || ui->hot==UI_FPS+i) wd_fill(c,r,7,chosen ? p.blue : p.hover);
        WCHAR fps[16];
        swprintf(fps,WD_LEN(fps),L"%d",rates[i]);
        wd_text(c,r,fps,14,WD_BOLD,WD_MIDDLE,chosen ? p.on_blue : p.ink);
        action(ui,UI_FPS+i,r,fps);
    }
    wd_fill(c,BOX(x+17,y+60,width-34,1),0,p.line);
    toggle(ui,BOX(x+1,y+61,width-2,57),UI_COVERED,
           small ? L"Пауза при перекрытии" : L"Приостанавливать отрисовку, когда экран перекрыт",options.pause_covered,PAUSE);
    wd_fill(c,BOX(x+17,y+118,width-34,1),0,p.line);
    toggle(ui,BOX(x+1,y+119,width-2,58),UI_SYNC_HIDDEN,
           L"Учитывать время, пока обои скрыты",options.sync_hidden,0xe895);
    y+=59;
    wd_fill(c,BOX(x+17,y+118,width-34,1),0,p.line);
    toggle(ui,BOX(x+1,y+119,width-2,58),UI_BATTERY,
           small ? L"Пауза на батарее" : L"Приостанавливать видео при работе от батареи",options.pause_battery,0xe850);
    wd_fill(c,BOX(x+17,y+177,width-34,1),0,p.line);
    wd_glyph(c,BOX(x+16,y+178,26,57),0xe950,17,p.muted);
    wd_text(c,BOX(x+54,y+178,132,57),L"Видеокарта",15,WD_NORMAL,WD_LEFT,p.ink);
    const WCHAR *devices[]={small ? L"Экран" : L"По монитору",L"Экономия",small ? L"Скорость" : L"Производительность"};
    int group=small ? 288 : 410;
    sx=x+width-group-20;
    wd_fill(c,BOX(sx,y+188,group,36),9,p.soft);
    for (int i=0;i<3;i++) {
        int cell=small ? 94 : 116;
        WdRect r=BOX(sx+3+i*cell,y+191,i==2 ? group-2*cell-6 : cell,30);
        bool chosen=(int)options.gpu==i;
        if (chosen || ui->hot==UI_GPU+i) wd_fill(c,r,7,chosen ? p.blue : p.hover);
        wd_text(c,r,devices[i],13,WD_BOLD,WD_MIDDLE,chosen ? p.on_blue : p.ink);
        action(ui,UI_GPU+i,r,devices[i]);
    }
    wd_fill(c,BOX(x+17,y+235,width-34,1),0,p.line);
    wd_glyph(c,BOX(x+16,y+236,26,58),0xe823,17,p.muted);
    wd_text(c,BOX(x+54,y+236,width-257,58),
            small ? L"Выгрузка при автопаузе" : L"Выгружать видео из памяти при автоматической паузе",
            15,WD_NORMAL,WD_LEFT,p.ink);
    WCHAR delay[32];
    ui_delay_text(delay,WD_LEN(delay),options.unload_seconds);
    dropdown(ui,UI_UNLOAD_AFTER,BOX(x+width-199,y+247,178,36),0,delay);
    y+=311;
    wd_text(c,BOX(x,y,178,26),L"Звук и переходы",16,WD_BOLD,WD_LEFT,p.ink);
    const WCHAR *audio=L"Выключен";
    if (options.sound && options.speaker<(unsigned)ui->status.count) {
        WdScreen *speaker=&ui->status.screen[options.speaker];
        audio=speaker->rule==WD_RULE_MUTE ? L"Приглушено по правилу приложения" :
            !options.volume ? L"Громкость на нуле" :
            speaker->sound==WD_SOUND_PLAYING ? L"Воспроизводится" :
            speaker->sound==WD_SOUND_MISSING ? L"В видео нет звуковой дорожки" :
            speaker->sound==WD_SOUND_ERROR ? L"Не удалось воспроизвести звук" :
            speaker->sound==WD_SOUND_OPENING ? L"Подключение…" : L"Ожидание видео";
    } else if (options.sound) audio=L"Экран отключён";
    wd_text(c,BOX(x+178,y,width-178,26),audio,13,WD_NORMAL,WD_RIGHT,p.muted);
    y+=37;
    wd_fill(c,BOX(x,y,width,238),12,p.panel);
    wd_border(c,BOX(x,y,width,238),12,p.line,1);
    toggle(ui,BOX(x+1,y+1,width-2,57),UI_SOUND,L"Звук видеообоев",options.sound,
           options.sound ? 0xe767 : 0xe74f);
    wd_fill(c,BOX(x+17,y+58,width-34,1),0,p.line);
    wd_glyph(c,BOX(x+16,y+59,26,59),0xe995,17,p.muted);
    wd_text(c,BOX(x+54,y+59,120,59),L"Громкость",15,WD_NORMAL,WD_LEFT,p.ink);
    int level=ui->adjusting ? ui->volume : (int)options.volume;
    int bar=width>610 ? 320 : 190;
    int start=x+width-85-bar;
    int fill=MulDiv(bar,level,100);
    wd_fill(c,BOX(start,y+86,bar,5),3,p.line);
    if (fill) wd_fill(c,BOX(start,y+86,fill,5),3,p.blue);
    wd_fill(c,BOX(start+fill-9,y+79,18,18),9,p.blue);
    wd_fill(c,BOX(start+fill-5,y+83,10,10),5,p.on_blue);
    WCHAR value[72];
    swprintf(value,WD_LEN(value),L"%d %%",level);
    wd_text(c,BOX(x+width-71,y+59,51,59),value,14,WD_BOLD,WD_RIGHT,p.ink);
    swprintf(value,WD_LEN(value),L"Громкость, %d %%",level);
    action(ui,UI_VOLUME,BOX(start-10,y+69,bar+20,38),value);
    wd_fill(c,BOX(x+17,y+118,width-34,1),0,p.line);
    wd_glyph(c,BOX(x+16,y+119,26,58),MONITOR,17,p.muted);
    wd_text(c,BOX(x+54,y+119,width-257,58),small ? L"Источник звука" : L"Воспроизводить звук с экрана",
            15,WD_NORMAL,WD_LEFT,p.ink);
    swprintf(value,WD_LEN(value),L"Экран %u",options.speaker+1);
    dropdown(ui,UI_SPEAKER,BOX(x+width-199,y+130,178,36),0,value);
    wd_fill(c,BOX(x+17,y+177,width-34,1),0,p.line);
    wd_glyph(c,BOX(x+16,y+178,26,59),0xe8c8,17,p.muted);
    wd_text(c,BOX(x+54,y+178,width-257,59),small ? L"Переход между сценами" :
            L"Плавный переход изображения и звука в плейлистах",15,WD_NORMAL,WD_LEFT,p.ink);
    ui_fade_text(value,WD_LEN(value),options.fade_ms);
    dropdown(ui,UI_FADE,BOX(x+width-199,y+190,178,36),0,value);
    y+=255;
    wd_text(c,BOX(x,y,width,26),L"Приложение",16,WD_BOLD,WD_LEFT,p.ink);
    y+=37;
    wd_fill(c,BOX(x,y,width,113),12,p.panel);
    wd_border(c,BOX(x,y,width,113),12,p.line,1);
    toggle(ui,BOX(x+1,y+1,width-2,55),UI_AUTOSTART,L"Запускать при входе в Windows",options.autostart,PLAY);
    wd_fill(c,BOX(x+17,y+56,width-34,1),0,p.line);
    toggle(ui,BOX(x+1,y+57,width-2,55),UI_THEME,L"Тёмная тема",p.dark,0xe708);
    y+=122;
    button(ui,UI_REPORT,BOX(x,y,202,39),SAVE,L"Сохранить отчёт",false);
    button(ui,UI_EXAMPLES,BOX(x+214,y,204,39),FOLDER,L"Добавить примеры",false);
finish:
    wd_unclip(c);
    for (int i=initial;i<ui->action_count;i++)
        ui->actions[i].bounds=clipped(ui->actions[i].bounds,BOX(0,top,ui->width,area));
    scroll_bar(ui,ui->width,top+5,area-10,max,ui->settings_scroll);
}

static void playlist_view(Library *ui,int bottom)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    WdListInfo *info=&ui->list.info;
    WdScreen *s=wd_screen(ui);
    bool active=s && info->id && s->playlist==info->id;
    bool compact=ui->width<945 || bottom<565;
    bool small=ui->width<790;
    int x=small ? 16 : 26,width=ui->width-x*2,right=x+width;
    if (!info->id) {
        int y=(bottom+60)/2-56;
        wd_fill(c,BOX(ui->width/2-36,y-84,72,72),23,p.tint);
        wd_glyph(c,BOX(ui->width/2-36,y-84,72,72),0xe8fd,32,p.blue);
        wd_text(c,BOX(x,y,width,38),ui->list_busy ? L"Загрузка…" : L"Первый плейлист",22,WD_BOLD,WD_MIDDLE,p.ink);
        if (!ui->list_busy) {
            wd_text(c,BOX(x,y+42,width,25),L"Соберите показ из фото и видео или задайте время смены фона.",
                    14,WD_NORMAL,WD_MIDDLE,p.muted);
            button(ui,UI_LIST_NEW,BOX(ui->width/2-193,y+88,200,43),PLUS,L"Создать плейлист",true);
            button(ui,UI_LIST_IMPORT,BOX(ui->width/2+17,y+88,176,43),0xe8e5,L"Импорт файла",false);
        }
        return;
    }
    int add=small ? 136 : 163;
    int create=small ? 37 : 175;
    int drop=width-add-create-192;
    if (drop>348) drop=348;
    dropdown(ui,UI_LIST_CHOOSE,BOX(x,82,drop,41),small ? 0 : 0xe8fd,info->name);
    icon(ui,UI_LIST_RENAME,BOX(x+drop+6,84,36,37),0xe70f,15,L"Переименовать плейлист",false);
    icon(ui,UI_LIST_DELETE,BOX(x+drop+44,84,36,37),0xe74d,15,L"Удалить плейлист",false);
    icon(ui,UI_LIST_IMPORT,BOX(x+drop+82,84,36,37),0xe8e5,16,L"Импорт плейлиста",false);
    if (info->count) icon(ui,UI_LIST_EXPORT,BOX(x+drop+120,84,36,37),0xe8de,16,L"Экспорт плейлиста",false);
    if (small) icon(ui,UI_LIST_NEW,BOX(right-add-create-10,84,36,37),PLUS,16,L"Новый плейлист",false);
    else button(ui,UI_LIST_NEW,BOX(right-add-create-12,82,create,41),PLUS,L"Новый плейлист",false);
    button(ui,UI_LIST_ADD,BOX(right-add,82,add,41),small ? 0 : PLUS,L"Добавить шаг",true);
    int left=compact ? width : width-340;
    const int chips[]={88,118,116,117,100,88};
    int pos=x,mode=ui->requested_mode && ui->mode_list==info->id ? ui->requested_mode-UI_LIST_MODE : ui_list_mode(info);
    bool events_menu=left<660;
    for (int i=0;i<(events_menu ? WD_DAILY : (int)WD_LEN(chips));i++) {
        chip(ui,UI_LIST_MODE+i,pos,141,chips[i],0,ui_order_name(i),i==mode);
        pos+=chips[i]+(small ? 2 : 5);
    }
    if (events_menu) dropdown(ui,UI_LIST_EVENTS,BOX(pos+3,140,146,35),0,
        mode>=WD_DAILY ? ui_order_name(mode) : L"Ещё режимы");
    if (!info->count) {
        int y=(bottom+179)/2-46;
        wd_text(c,BOX(x,y,width,36),L"Список пока пуст",20,WD_BOLD,WD_MIDDLE,p.ink);
        wd_text(c,BOX(x,y+37,width,26),ui->library.count ? L"Добавьте фото или видео из библиотеки." :
                L"Сначала добавьте фото или видео в библиотеку.",14,WD_NORMAL,WD_MIDDLE,p.muted);
        button(ui,ui->library.count ? UI_LIST_ADD : UI_ADD,BOX(ui->width/2-95,y+77,190,40),PLUS,
               ui->library.count ? L"Добавить шаг" : L"Добавить файлы",false);
        return;
    }
    WCHAR label[WD_TITLE+80],title[WD_TITLE];
    int tools=x+left;
    if (compact) {
        button(ui,active ? UI_LIST_STOP : UI_LIST_PLAY,BOX(x,190,small ? 138 : 179,38),
               active ? 0xe71a : PLAY,active ? L"Остановить" : L"Запустить",true);
        if (active) icon(ui,UI_LIST_PREV,BOX(x+(small ? 147 : 188),190,36,38),0xe892,15,L"Предыдущий шаг",false);
    } else {
        swprintf(label,WD_LEN(label),L"Шаги   ·   %u",info->count);
        wd_text(c,BOX(x+3,187,190,40),label,17,WD_BOLD,WD_LEFT,p.ink);
    }
    WCHAR fade[32];
    ui_fade_text(fade,WD_LEN(fade),ui->status.prefs.fade_ms);
    int scale=0;
    if (compact && ui->step>=0 && ui->step<(int)info->count) {
        WdItem *v=wd_find_item(ui,ui->list.steps[ui->step].asset);
        if (v && v->kind==WD_VIDEO && (!v->missing || v->original>0)) {
            bool restore=v->original>0;
            scale=left>=735 ? (restore ? 171 : 151) : 42;
            if (scale>42) scale_link(ui,BOX(tools-162-scale,192,scale-11,32),restore);
            else icon(ui,restore ? UI_LIST_RESTORE : UI_SCALE,BOX(tools-201,190,36,36),
                      restore ? 0xe7a7 : FULL,15,restore ? L"Вернуть исходник" : L"Апскейл видео",true);
        }
    }
    int space=left-168-scale-(compact ? (small ? 191 : 232) : 150);
    int fade_width=space>184 ? 184 : space;
    if (ui->status.prefs.fade_ms && fade_width>=150)
        swprintf(label,WD_LEN(label),L"Переход  ·  %ls",fade);
    else if (fade_width<120)
        wd_copy(label,WD_LEN(label),ui->status.prefs.fade_ms ? fade : L"Выкл.");
    else if (ui->status.prefs.fade_ms && !(ui->status.prefs.fade_ms%1000))
        swprintf(label,WD_LEN(label),L"Переход %ls",fade);
    else if (ui->status.prefs.fade_ms==500) wcscpy(label,L"Переход 0,5 с");
    else wd_copy(label,WD_LEN(label),fade);
    dropdown(ui,UI_FADE,BOX(tools-168-scale-fade_width,190,fade_width,36),0,label);
    icon(ui,UI_LIST_EDIT,BOX(tools-158,190,36,36),0xe70f,16,L"Изменить шаг",false);
    if (ui->step>0) icon(ui,UI_LIST_UP,BOX(tools-118,190,36,36),0xe74a,16,L"Переместить выше",false);
    else wd_glyph(c,BOX(tools-118,190,36,36),0xe74a,16,p.line);
    if (ui->step+1<(int)info->count)
        icon(ui,UI_LIST_DOWN,BOX(tools-78,190,36,36),0xe74b,16,L"Переместить ниже",false);
    else wd_glyph(c,BOX(tools-78,190,36,36),0xe74b,16,p.line);
    icon(ui,UI_LIST_REMOVE,BOX(tools-38,190,36,36),0xe74d,16,L"Убрать шаг",false);
    WdRect grid=BOX(x,238,left,bottom-251);
    ui->grid=grid;
    const int row=78;
    ui->list_max=(int)info->count*row-grid.h;
    if (ui->list_max<0) ui->list_max=0;
    if (ui->list_reveal) {
        ui->list_reveal=false;
        if (ui->step*row<ui->list_scroll) ui->list_scroll=ui->step*row;
        if ((ui->step+1)*row>ui->list_scroll+grid.h) ui->list_scroll=(ui->step+1)*row-grid.h;
    }
    if (ui->list_scroll<0) ui->list_scroll=0;
    if (ui->list_scroll>ui->list_max) ui->list_scroll=ui->list_max;
    wd_clip(c,grid);
    for (int i=ui->list_scroll/row;i<(int)info->count;i++) {
        int y=grid.y+i*row-ui->list_scroll;
        if (y>=grid.y+grid.h) break;
        WdStep *step=&ui->list.steps[i];
        WdItem *item=wd_find_item(ui,step->asset);
        bool current=active && s->position==(unsigned)(i+1),selected=i==ui->step;
        WdRect box=BOX(x+1,y+1,left-3,69);
        wd_fill(c,box,11,selected ? p.tint : ui->hot==UI_STEP+i ? p.hover : p.panel);
        wd_border(c,box,11,selected ? p.blue : p.line,selected ? 1.6f : 1);
        swprintf(label,WD_LEN(label),L"%d",i+1);
        if (current) wd_glyph(c,BOX(x+3,y+1,36,69),ui->status.manual==WD_AUTO ? PLAY : PAUSE,15,p.blue);
        else wd_text(c,BOX(x+3,y+1,36,69),label,14,WD_BOLD,WD_MIDDLE,p.faint);
        picture(ui,step->asset,BOX(x+41,y+10,89,51),7);
        const WCHAR *name=item ? wd_title(item,title) : L"Файл недоступен";
        wd_text(c,BOX(x+146,y+9,left-286,27),name,15,WD_BOLD,WD_LEFT,p.ink);
        swprintf(label,WD_LEN(label),L"%ls   ·   %ls",!item || item->missing ? L"Файл недоступен" :
                 item->kind==WD_VIDEO ? L"Видео" : L"Фото",wd_fit_name(step->fit));
        wd_text(c,BOX(x+146,y+36,left-286,23),label,13,WD_NORMAL,WD_LEFT,
                item && !item->missing ? p.muted : p.danger);
        if (info->trigger==WD_ON_THEME)
            wcscpy(label,i==0 ? L"Светлая" : i==1 ? L"Тёмная" : L"Вручную");
        else if (info->trigger==WD_ON_SIGNIN) wcscpy(label,L"При входе");
        else if (info->mode==WD_DAILY) swprintf(label,WD_LEN(label),L"%02u:%02u",step->minute/60,step->minute%60);
        else if (!step->seconds && item && item->kind==WD_VIDEO) wcscpy(label,L"До конца");
        else {
            unsigned sec=step->seconds ? step->seconds : WD_DEFAULT_SECONDS;
            if (!(sec%3600)) swprintf(label,WD_LEN(label),L"%u ч",sec/3600);
            else if (!(sec%60)) swprintf(label,WD_LEN(label),L"%u мин",sec/60);
            else swprintf(label,WD_LEN(label),L"%u с",sec);
        }
        wd_text(c,BOX(x+left-130,y+1,91,69),label,14,WD_BOLD,WD_RIGHT,selected ? p.blue : p.muted);
        wd_glyph(c,BOX(x+left-32,y+1,24,69),ARROW,11,p.faint);
        swprintf(label,WD_LEN(label),L"Шаг %d. %ls",i+1,name);
        action(ui,UI_STEP+i,clipped(box,grid),label);
    }
    wd_unclip(c);
    scroll_bar(ui,x+left+14,grid.y,grid.h-10,ui->list_max,ui->list_scroll);
    if (compact) return;
    int side=right-316,y=144;
    WdRect panel=BOX(side,y,316,bottom-164);
    wd_fill(c,panel,14,p.panel);
    wd_border(c,panel,14,p.line,1);
    int idx=ui->step<(int)info->count ? ui->step : 0;
    WdStep *selected=&ui->list.steps[idx];
    WdItem *item=wd_find_item(ui,selected->asset);
    int cover=panel.h>450 ? 160 : 122;
    swprintf(label,WD_LEN(label),L"Шаг %d из %u",idx+1,info->count);
    bool restore=item && item->kind==WD_VIDEO && item->original>0;
    bool can_scale=item && item->kind==WD_VIDEO && !item->missing;
    int link=restore ? 160 : can_scale ? 140 : 0;
    wd_text(c,BOX(side+18,y+9,link ? 276-link : 280,38),label,16,WD_BOLD,WD_LEFT,p.ink);
    if (link) scale_link(ui,BOX(side+300-link,y+14,link,28),restore);
    picture(ui,selected->asset,BOX(side+16,y+55,284,cover),10);
    int below=y+cover+66;
    wd_text(c,BOX(side+17,below,283,29),item ? wd_title(item,title) : L"Файл недоступен",
            16,WD_BOLD,WD_LEFT,p.ink);
    if (item) {
        swprintf(label,WD_LEN(label),L"%d × %d   ·   %ls",item->width,item->height,wd_fit_name(selected->fit));
        wd_text(c,BOX(side+17,below+29,283,25),label,13,WD_NORMAL,WD_LEFT,p.muted);
    }
    if (below+109<bottom-144)
        button(ui,UI_LIST_EDIT,BOX(side+16,below+67,284,40),0xe70f,L"Настроить шаг",false);
    int base=bottom-144;
    wd_fill(c,BOX(side+16,base,284,1),0,p.line);
    swprintf(label,WD_LEN(label),L"Экран %d   ·   %ls",ui->index+1,active ? L"Плейлист активен" : L"Готов к показу");
    wd_text(c,BOX(side+16,base+9,284,39),label,14,WD_BOLD,WD_LEFT,active ? p.ok : p.muted);
    if (active) {
        icon(ui,UI_LIST_PREV,BOX(side+16,base+59,41,43),0xe892,16,L"Предыдущий шаг",false);
        button(ui,UI_LIST_STOP,BOX(side+67,base+59,232,43),0xe71a,L"Остановить показ",false);
    } else button(ui,UI_LIST_PLAY,BOX(side+16,base+59,284,43),PLAY,L"Запустить показ",true);
}

static WdRect display_area(Library *ui,unsigned mask)
{
    WdRect panels[WD_MAX_OUTPUTS]={};
    unsigned count=0;
    for (int i=0;i<ui->status.count;i++) if (mask&(1u<<i)) panels[count++]=ui->status.screen[i].bounds;
    return wd_layout_bounds(panels,count);
}

static WdRect scaled(WdRect a,WdRect bounds,WdRect out)
{
    if (!bounds.w || !bounds.h) return (WdRect){};
    int left=MulDiv(a.x-bounds.x,out.w,bounds.w),top=MulDiv(a.y-bounds.y,out.h,bounds.h);
    int w=MulDiv(a.x-bounds.x+a.w,out.w,bounds.w)-left,h=MulDiv(a.y-bounds.y+a.h,out.h,bounds.h)-top;
    return BOX(out.x+left,out.y+top,w>0 ? w : 1,h>0 ? h : 1);
}

static void display_preview(Library *ui,WdRect rect,WdCommand choice,int index)
{
    WdScreen *s=&ui->status.screen[index];
    unsigned bit=1u<<index;
    bool picked=(choice.members&bit)!=0;
    WdAssignment a=s->asset;
    WdRect area=s->bounds;
    if (picked) {
        if (!ui->layout_current) a=ui->layout_preview;
        else if (choice.layout!=WD_SINGLE) a=ui->status.screen[choice.index].asset;
        if (choice.layout==WD_SPAN) area=display_area(ui,choice.members);
    } else if (s->layout==WD_SPAN) area=display_area(ui,s->members&~choice.members);
    Palette p=ui->colors;
    WdCanvas *c=ui->draw;
    WdRect r=inset(rect,5);
    int id=UI_LAYOUT_MONITOR+index;
    if (r.w<8 || r.h<8) return;
    wd_fill(c,r,6,a.id ? color(a.matte) : p.soft);
    Poster *poster=wd_cached(ui,a.id);
    WdItem *v=wd_find_item(ui,a.id);
    if (v && poster && poster->texture && v->width>0 && v->height>0) {
        WdBlit viewport=wd_viewport(v->width,v->height,a.fit,area,s->bounds);
        if (viewport.target.w>0 && viewport.target.h>0) {
            WdRect t=scaled(viewport.target,BOX(0,0,s->bounds.w,s->bounds.h),r);
            WdRect crop=scaled(viewport.source,BOX(0,0,v->width,v->height),BOX(0,0,poster->w,poster->h));
            if (crop.x>=poster->w) crop.x=poster->w-1;
            if (crop.y>=poster->h) crop.y=poster->h-1;
            wd_blit(c,poster->texture,t,crop,t.w==r.w && t.h==r.h ? 6 : 0);
        }
    }
    if (!picked) wd_shade(c,r,6,p.panel,.46f);
    wd_border(c,inset(r,-2),8,picked ? p.blue : ui->hot==id ? p.faint : p.line,picked ? 2 : 1);
    WCHAR label[112],num[5];
    swprintf(num,WD_LEN(num),L"%d",index+1);
    swprintf(label,WD_LEN(label),L"Экран %d, %d × %d%ls, %ls",index+1,s->bounds.w,s->bounds.h,
             s->primary ? L", основной" : L"",picked ? L"выбран" : L"не выбран");
    if (r.w>=25 && r.h>=25) {
        int n=r.w>=76 && r.h>=64 ? 36 : 24;
        WdRect badge=BOX(r.x+(r.w-n)/2,r.y+(r.h-n)/2,n,n);
        wd_shade(c,badge,9,0x101827,.78f);
        wd_text(c,badge,num,n==36 ? 19 : 14,WD_BOLD,WD_MIDDLE,WHITE);
    }
    if (r.w>145 && r.h>99) {
        WCHAR size[40];
        swprintf(size,WD_LEN(size),L"%d × %d",s->bounds.w,s->bounds.h);
        WdRect tag=BOX(r.x+(r.w-112)/2,r.y+r.h-32,112,23);
        wd_shade(c,tag,6,0x101827,.73f);
        wd_text(c,tag,size,12,WD_NORMAL,WD_MIDDLE,WHITE);
    }
    action(ui,id,r,label);
}

static void layouts_view(Library *ui,int bottom)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    bool compact=ui->width<830,shorter=bottom<563;
    int x=compact ? 16 : 26,w=ui->width-2*x,right=x+w;
    int map_y=shorter ? 121 : 146;
    int saves_y=bottom-(shorter ? 78 : 101);
    int controls_y=saves_y-(shorter ? 62 : 83);
    int map_h=controls_y-map_y-(shorter ? 12 : 18);
    WdCommand choice=ui_layout_choice(ui);
    wd_text(c,BOX(x,shorter ? 67 : 73,w-254,44),L"Экраны",25,WD_BOLD,WD_LEFT,p.ink);
    if (!shorter) wd_text(c,BOX(x,111,w-249,23),compact ? L"Выберите экраны на схеме" :
        L"Нажмите на экран, чтобы включить его в группу или убрать из неё",14,WD_NORMAL,WD_LEFT,p.muted);
    int buttons_y=shorter ? 72 : 87;
    button(ui,UI_LAYOUT_ALL,BOX(right-247,buttons_y,120,37),0,L"Выбрать все",false);
    button(ui,UI_IDENTIFY,BOX(right-117,buttons_y,117,37),0,L"Определить",false);

    WdRect panel=BOX(x,map_y,w,map_h);
    wd_fill(c,panel,15,p.panel);
    wd_border(c,panel,15,p.line,1);
    int gap=shorter ? 10 : 24;
    WdRect inside=BOX(x+gap,map_y+gap,w-2*gap,map_h-2*gap-42);
    WdRect entire=display_area(ui,~0u);
    int count=ui->status.count;
    if (entire.w && entire.h) {
        WdRect map=wd_fit(entire.w,entire.h,inside.w,inside.h,WD_CONTAIN).target;
        map.x+=inside.x;
        map.y+=inside.y;
        for (int i=0;i<count;i++) display_preview(ui,scaled(ui->status.screen[i].bounds,entire,map),choice,i);
    } else wd_text(c,inside,L"Подключите монитор",15,WD_NORMAL,WD_MIDDLE,p.muted);
    int cell=compact ? 41 : 48;
    for (int i=0;i<count;i++) {
        WCHAR name[48],num[5];
        bool selected=(ui->layout_mask&(1u<<i))!=0;
        swprintf(name,WD_LEN(name),L"Экран %d, %ls",i+1,selected ? L"выбран" : L"не выбран");
        swprintf(num,WD_LEN(num),L"%d",i+1);
        WdRect r=BOX(x+(w-count*cell)/2+i*cell+3,map_y+map_h-(shorter ? 42 : 53),cell-6,32);
        int id=UI_LAYOUT_NUM+i;
        wd_fill(c,r,8,selected ? p.tint : ui->hot==id ? p.hover : p.soft);
        wd_border(c,r,8,selected ? p.blue : p.line,1);
        wd_text(c,r,num,14,WD_BOLD,WD_MIDDLE,selected ? p.blue : p.muted);
        action(ui,id,r,name);
    }
    WdRect span=display_area(ui,choice.members);
    if (!compact && span.w && choice.layout==WD_SPAN && (!shorter || count<8)) {
        WCHAR resolution[80];
        swprintf(resolution,WD_LEN(resolution),L"Полотно   %d × %d",span.w,span.h);
        wd_text(c,BOX(x+15,map_y+map_h-(shorter ? 42 : 53),181,32),resolution,13,WD_NORMAL,WD_LEFT,p.muted);
    }
    if (!compact && ui->status.switching) wd_text(c,BOX(right-188,map_y+map_h-(shorter ? 42 : 53),171,32),
        ui->status.manual==WD_AUTO ? L"Подготовка кадров…" : L"Ожидает запуска",13,WD_NORMAL,WD_RIGHT,p.blue);

    int source_width=w-(compact ? 275 : 584);
    int mode_x=x+source_width+12;
    int go_width=compact ? 113 : 157;
    int go_x=right-go_width;
    int mode_w=go_x-mode_x-12;
    int line=controls_y+(shorter ? 5 : 24);
    if (!shorter) {
        wd_text(c,BOX(x,controls_y-4,source_width,23),L"Файл или плейлист",13,WD_BOLD,WD_LEFT,p.muted);
        wd_text(c,BOX(mode_x,controls_y-4,mode_w,23),L"Размещение",13,WD_BOLD,WD_LEFT,p.muted);
    }
    WCHAR title[WD_TITLE];
    if (ui->layout_current) {
        if (choice.layout==WD_SINGLE) wcscpy(title,L"Оставить текущие обои");
        else swprintf(title,WD_LEN(title),L"Обои экрана %d",choice.index+1);
    } else if (ui->layout_list) {
        wcscpy(title,L"Плейлист");
        for (unsigned i=0;i<ui->sources.count;i++) if (ui->sources.items[i].id==ui->layout_list)
            wd_copy(title,WD_LEN(title),ui->sources.items[i].name);
    } else {
        WdItem *item=wd_find_item(ui,ui->layout_preview.id);
        if (item) wd_title(item,title);
        else wcscpy(title,L"Выберите файл");
    }
    dropdown(ui,UI_LAYOUT_SOURCE,BOX(x,line,source_width,42),ui->layout_list ? 0xe8fd : GALLERY,title);
    if (compact) dropdown(ui,UI_LAYOUT_CHOOSE,BOX(mode_x,line,mode_w,42),0,ui_layout_name(choice.layout));
    else {
        wd_fill(c,BOX(mode_x,line,mode_w,42),9,p.soft);
        for (int i=0;i<3;i++) {
            WdLayout mode=(WdLayout)i;
            int id=UI_LAYOUT_MODE+i;
            bool active=choice.layout==mode;
            WdRect r=BOX(mode_x+3+i*(mode_w-6)/3,line+3,(mode_w-6)/3,36);
            if (active || ui->hot==id) wd_fill(c,r,7,active ? p.panel : p.hover);
            if (active) wd_border(c,r,7,p.blue,1);
            wd_text(c,r,ui_layout_name(mode),14,WD_BOLD,WD_MIDDLE,active ? p.blue : p.muted);
            action(ui,id,r,ui_layout_name(mode));
        }
    }
    button(ui,UI_LAYOUT_APPLY,BOX(go_x,line,go_width,42),0,ui->status.switching ? L"Отменить" : L"Применить",true);

    wd_fill(c,BOX(x,saves_y,w,1),0,p.line);
    int row_y=saves_y+(shorter ? 18 : 32);
    int save_w=compact ? 115 : 217;
    int restore_w=compact ? 108 : 126;
    int left=x;
    if (!compact) {
        wd_text(c,BOX(x,row_y-5,200,26),L"Раскладки",17,WD_BOLD,WD_LEFT,p.ink);
        wd_text(c,BOX(x,row_y+20,202,26),L"Все подключённые экраны",13,WD_NORMAL,WD_LEFT,p.muted);
        left+=202;
    }
    const WdProfile *profile=ui_profile(ui);
    int save_x=right-save_w,remove_x=save_x-52,restore_x=remove_x-restore_w-9;
    if (profile) {
        dropdown(ui,UI_PROFILE_PICK,BOX(left,row_y,restore_x-left-10,41),compact ? 0 : MONITOR,profile->name);
        button(ui,UI_PROFILE_APPLY,BOX(restore_x,row_y,restore_w,41),0,compact ? L"Загрузить" : L"Восстановить",false);
        icon(ui,UI_PROFILE_DELETE,BOX(remove_x,row_y,41,41),0xe74d,16,L"Удалить раскладку",false);
    } else wd_text(c,BOX(left,row_y,save_x-left-10,41),ui->layout_busy ? L"Загрузка…" : L"Нет сохранённых раскладок",
                   14,WD_NORMAL,WD_LEFT,p.muted);
    button(ui,UI_LAYOUT_SAVE,BOX(save_x,row_y,save_w,41),compact ? 0 : SAVE,
           compact ? L"Сохранить" : L"Сохранить текущую",false);
}

static void scale_options(Library *ui,WdRect r,const WdItem *source,bool size)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    ScalePanel *page=&ui->scale;
    const WCHAR *sizes[]={L"В 2 раза",L"720p",L"1080p",L"1440p",L"4K"};
    const WCHAR *detail[]={L"Мягко",L"Баланс",L"Чётко"};
    int n=size ? WD_SCALE_COUNT : WD_DETAIL_COUNT;
    int first=size ? UI_SCALE_SIZE : UI_SCALE_DETAIL;
    int value=size ? (int)page->target : (int)page->detail;
    int gap=ui->width<650 ? 6 : 10;
    for (int i=0;i<n;i++) {
        int a=(r.w+gap)*i/n,b=(r.w+gap)*(i+1)/n;
        WdRect option=BOX(r.x+a,r.y,b-a-gap,r.h);
        int x,y;
        bool enabled=!size || wd_scale_dimensions(source->width,source->height,(WdScaleTarget)i,&x,&y);
        bool selected=i==value && enabled;
        unsigned bg=selected ? p.tint : enabled && ui->hot==first+i && !page->thread ? p.hover : p.panel;
        if (p.contrast && selected) bg=p.blue;
        wd_fill(c,option,9,bg);
        wd_border(c,option,9,selected ? p.blue : p.line,selected ? 1.5f : 1);
        unsigned ink=selected ? (p.contrast ? p.on_blue : p.blue) : enabled ? p.ink : p.faint;
        const WCHAR *name=size ? sizes[i] : detail[i];
        wd_text(c,option,name,14,WD_BOLD,WD_MIDDLE,ink);
        if (enabled && !page->thread) action(ui,first+i,option,name);
    }
}

static void comparison_picture(Library *ui,WdRect r)
{
    WdCanvas *c=ui->draw;
    ScalePanel *page=&ui->scale;
    Palette p=ui->colors;
    if (!page->images[0]) {
        int y=r.y+r.h/2;
        wd_fill(c,r,12,p.panel);
        wd_border(c,r,12,p.line,1);
        if (FAILED(page->sample_error)) {
            wd_text(c,BOX(r.x,y-54,r.w,28),L"Не удалось показать кадр",17,WD_BOLD,WD_MIDDLE,p.ink);
            wd_text(c,BOX(r.x+8,y-25,r.w-16,24),wd_error(page->sample_error),14,WD_NORMAL,WD_MIDDLE,p.muted);
            button(ui,UI_SCALE_COMPARE,BOX(r.x+(r.w-150)/2,y+11,150,39),0,L"Попробовать ещё",false);
        } else wd_text(c,r,L"Готовим кадр…",16,WD_BOLD,WD_MIDDLE,p.muted);
        return;
    }
    // Both halves use exactly the same destination and sample rectangle.
    // Clipping the second draw avoids a one-pixel jump while dragging.
    int scale=page->zoom ? 2 : 1;
    int w=MulDiv(r.w,ui->dpi,96),h=MulDiv(r.h,ui->dpi,96);
    if (w>page->patch_w || h>page->patch_h) {
        WdRect crop=wd_fit(page->patch_w,page->patch_h,r.w,r.h,WD_COVER).source;
        w=crop.w;
        h=crop.h;
    }
    w=(w+scale-1)/scale;
    h=(h+scale-1)/scale;
    WdRect src=BOX((page->patch_w-w)/2,(page->patch_h-h)/2,w,h);
    int split=r.x+MulDiv(r.w,page->split,1000),right=r.x+r.w,cy=r.y+r.h/2;
    wd_blit(c,page->images[0],r,src,12);
    if (split<right) {
        wd_clip(c,BOX(split,r.y,right-split,r.h));
        wd_blit(c,page->images[1],r,src,12);
        wd_unclip(c);
    }
    if (split-r.x>122) {
        WdRect tag=BOX(r.x+13,r.y+13,98,30);
        wd_shade(c,tag,8,BLACK,.67f);
        wd_text(c,tag,L"Исходник",14,WD_BOLD,WD_MIDDLE,WHITE);
    }
    if (right-split>122) {
        WdRect tag=BOX(right-111,r.y+13,98,30);
        wd_shade(c,tag,8,BLACK,.67f);
        wd_text(c,tag,L"Апскейл",14,WD_BOLD,WD_MIDDLE,WHITE);
    }
    if (split>r.x+3 && split<right-3) {
        wd_shade(c,BOX(split-2,r.y,4,r.h),0,BLACK,.32f);
        wd_fill(c,BOX(split-1,r.y,2,r.h),0,WHITE);
    }
    int cx=split<r.x+18 ? r.x+18 : split>right-18 ? right-18 : split;
    wd_shade(c,BOX(cx-18,cy-17,36,36),18,BLACK,.35f);
    wd_fill(c,BOX(cx-16,cy-16,32,32),16,WHITE);
    wd_glyph(c,BOX(cx-14,cy-11,14,22),0xe76b,11,0x142036);
    wd_glyph(c,BOX(cx,cy-11,14,22),0xe76c,11,0x142036);
    if (page->thread) {
        WdRect status=BOX(r.x+(r.w-144)/2,r.y+r.h-43,144,31);
        wd_shade(c,status,8,BLACK,.7f);
        wd_text(c,status,L"Обновляем кадр…",13,WD_NORMAL,WD_MIDDLE,WHITE);
    }
    WCHAR name[108];
    swprintf(name,WD_LEN(name),L"Исходник %d %%, апскейл %d %%. Стрелки меняют границу, Enter возвращает в центр.",
             (page->split+5)/10,100-(page->split+5)/10);
    action(ui,UI_SCALE_SPLIT,r,name);
}

static void comparison_view(Library *ui,WdItem *v,int bottom)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    ScalePanel *page=&ui->scale;
    int width=ui->width<1040 ? ui->width-40 : 1000;
    int x=(ui->width-width)/2,right=x+width;
    bool dense=bottom<600,narrow=width<690;
    int y=dense ? 69 : 78;
    icon(ui,UI_SCALE_BACK,BOX(x,y,36,36),BACK,18,L"Назад к апскейлу",false);
    wd_text(c,BOX(x+48,y,width-48,36),L"Сравнение кадра",dense ? 20 : 24,WD_BOLD,WD_LEFT,p.ink);
    int w,h;
    WCHAR text[128];
    if (v && wd_scale_dimensions(v->width,v->height,page->target,&w,&h)) {
        swprintf(text,WD_LEN(text),L"%d × %d   →   %d × %d",v->width,v->height,w,h);
        wd_text(c,BOX(x+250,y,width-250,36),text,14,WD_BOLD,WD_RIGHT,p.blue);
    }
    int top=y+(dense ? 46 : 54);
    int controls=bottom-(dense ? 127 : 155);
    comparison_picture(ui,BOX(x,top,width,controls-top-(dense ? 8 : 13)));
    int bh=dense ? 33 : 38,bw=narrow ? 56 : 65;
    unsigned stamp=page->sample_ms;
    if (page->images[0]) swprintf(text,WD_LEN(text),L"%u:%02u,%02u",stamp/60000,stamp/1000%60,stamp/10%100);
    else wd_copy(text,WD_LEN(text),L"Кадр");
    wd_text(c,BOX(x,controls,75,bh),text,14,WD_BOLD,WD_LEFT,p.ink);
    for (int i=0;i<3;i++) {
        WdRect box=BOX(x+78+i*(bw+6),controls,bw,bh);
        bool selected=page->sample==15u+35u*i;
        const WCHAR *name=i==0 ? L"15 %" : i==1 ? L"50 %" : L"85 %";
        wd_fill(c,box,8,selected ? p.tint : ui->hot==UI_SCALE_FRAME+i ? p.hover : p.panel);
        wd_border(c,box,8,selected ? p.blue : p.line,1);
        wd_text(c,box,name,13,WD_BOLD,WD_MIDDLE,selected ? p.blue : p.ink);
        if (!page->thread) action(ui,UI_SCALE_FRAME+i,box,name);
    }
    if (width>=690)
        wd_text(c,BOX(x+295,controls,width-467,bh),width<780 ? L"Мышь или стрелки ← →" :
                L"Двигайте границу мышью или стрелками",
                13,WD_NORMAL,WD_MIDDLE,p.muted);
    if (page->images[0])
        button(ui,UI_SCALE_ZOOM,BOX(right-152,controls,152,bh),0,page->zoom ? L"Вернуть масштаб" : L"Увеличить вдвое",false);
    y=controls+bh+(dense ? 5 : 12);
    wd_text(c,BOX(x,y,92,26),L"Резкость",14,WD_BOLD,WD_LEFT,p.ink);
    wd_text(c,BOX(x+92,y,width-92,26),narrow ? L"Фрагмент до сжатия MP4" :
            L"Показан центральный фрагмент до сжатия MP4",13,WD_NORMAL,WD_RIGHT,p.muted);
    y+=dense ? 28 : 33;
    scale_options(ui,BOX(x,y,width-(narrow ? 116 : 163),bh+3),v,false);
    button(ui,UI_SCALE_DONE,BOX(right-(narrow ? 106 : 151),y,narrow ? 106 : 151,bh+3),0,L"Готово",true);
}

static void scale_view(Library *ui,int bottom)
{
    WdCanvas *c=ui->draw;
    Palette p=ui->colors;
    ScalePanel *page=&ui->scale;
    WdItem *v=wd_find_item(ui,page->source);
    if (page->comparing) {
        comparison_view(ui,v,bottom);
        return;
    }
    bool dense=bottom<609,narrow=ui->width<720;
    int width=ui->width<856 ? ui->width-40 : 816;
    int x=(ui->width-width)/2,right=x+width,y=dense ? 69 : 82;
    icon(ui,UI_SCALE_BACK,BOX(x,y,36,36),BACK,18,page->playlist ? L"Назад к плейлисту" : L"Назад в библиотеку",false);
    wd_text(c,BOX(x+48,y,width-48,36),L"Апскейл видео",dense ? 21 : 25,WD_BOLD,WD_LEFT,p.ink);
    if (!narrow) {
        wd_glyph(c,BOX(right-167,y,22,36),MONITOR,15,p.muted);
        wd_text(c,BOX(right-138,y,138,36),L"На этом компьютере",13,WD_NORMAL,WD_LEFT,p.muted);
    }
    y+=dense ? 44 : 56;
    if (!v || v->kind!=WD_VIDEO) {
        wd_text(c,BOX(x,y,width,38),L"Исходное видео недоступно.",16,WD_NORMAL,WD_LEFT,p.danger);
        if (page->thread) button(ui,UI_SCALE_CANCEL,BOX(x,y+54,145,40),0,L"Отменить",false);
        if (page->output) button(ui,UI_SCALE_RESULT,BOX(x,y+54,205,40),0,L"Открыть в библиотеке",true);
        return;
    }
    int w,h;
    bool valid=wd_scale_dimensions(v->width,v->height,page->target,&w,&h);
    bool duration_ok=v->duration>0 && v->duration<=WD_SCALE_MAX_TIME;
    unsigned rate=valid ? wd_scale_bitrate(w,h,v->fps1000) : 0;
    uint64_t bytes=valid && duration_ok ? ((uint64_t)rate+200000)*
        (uint64_t)(v->duration/WD_MS_100NS)/8000 : 0;
    bool large=valid && wd_scale_reserve(rate,v->duration)>WD_SCALE_MAX_BYTES;
    int card=dense ? 80 : 132,pad=dense ? 10 : 16;
    int thumb=card-2*pad,pw=thumb*16/9;
    wd_fill(c,BOX(x,y,width,card),13,p.panel);
    wd_border(c,BOX(x,y,width,card),13,p.line,1);
    picture(ui,v->id,BOX(x+pad,y+pad,pw,thumb),8);
    int left=x+pad+pw+(dense ? 14 : 21),tw=right-left-pad;
    WCHAR name[WD_TITLE],text[160];
    bool compare=valid && duration_ok && !v->missing && !page->thread;
    int preview_width=narrow ? 117 : 154;
    int room=compare && (dense || !narrow) ? tw-preview_width-10 : tw;
    wd_text(c,BOX(left,y+pad,room,dense ? 26 : 31),wd_title(v,name),dense ? 16 : 19,WD_BOLD,WD_LEFT,p.ink);
    if (valid) swprintf(text,WD_LEN(text),L"%d × %d    →    %d × %d",v->width,v->height,w,h);
    else swprintf(text,WD_LEN(text),L"%d × %d",v->width,v->height);
    wd_text(c,BOX(left,y+pad+(dense ? 28 : 33),room,29),text,room<230 ? 13 : 15,WD_BOLD,WD_LEFT,p.blue);
    if (!dense) {
        swprintf(text,WD_LEN(text),L"%ld:%02ld   ·   %d кадр/с   ·   %.1f МБ",
                 (long)(v->duration/WD_SECOND/60),(long)(v->duration/WD_SECOND%60),
                 (v->fps1000+500)/1000,v->stamp.bytes/1048576.);
        if (!compare || !narrow) wd_text(c,BOX(left,y+pad+66,room,28),text,14,WD_NORMAL,WD_LEFT,p.muted);
    }
    if (compare) {
        int bx=narrow && !dense ? left : right-pad-preview_width;
        int by=narrow && !dense ? y+pad+66 : y+(card-40)/2;
        button(ui,UI_SCALE_COMPARE,BOX(bx,by,preview_width,narrow && !dense ? 35 : 40),
               0,narrow ? L"Сравнить" : L"Сравнить кадр",false);
    }
    y+=card+(dense ? 8 : 18);
    int label=dense ? 24 : 32,height=dense ? 38 : 45;
    wd_text(c,BOX(x,y,width,label),L"Размер копии",15,WD_BOLD,WD_LEFT,p.ink);
    WdScaleChoice choice=ui_scale_choice(ui,v);
    int sx,sy;
    if (choice.target<WD_SCALE_COUNT && wd_scale_dimensions(v->width,v->height,choice.target,&sx,&sy)) {
        WdScreen *s=wd_screen(ui);
        const WCHAR *area=!choice.copy_fits ? L"Максимум" :
            s && s->layout==WD_SPAN ? L"Для панорамы" :
            s && s->layout==WD_DUPLICATE ? L"Для экранов" : L"Для экрана";
        swprintf(text,WD_LEN(text),L"%ls   ·   %d × %d",area,sx,sy);
        wd_text(c,BOX(x+130,y,width-130,label),choice.original_fits ? L"Исходного размера достаточно" : text,
                13,WD_NORMAL,WD_RIGHT,p.muted);
    }
    scale_options(ui,BOX(x,y+label+(dense ? 2 : 5),width,height),v,true);
    y+=label+height+(dense ? 10 : 21);
    wd_text(c,BOX(x,y,width,label),L"Резкость",15,WD_BOLD,WD_LEFT,p.ink);
    if (!narrow) {
        const WCHAR *hints[]={L"Без дополнительного усиления контуров",L"Лёгкое подчёркивание деталей",
                              L"Сильнее выделяет контуры и шум"};
        wd_text(c,BOX(x+170,y,width-170,label),hints[page->detail],13,WD_NORMAL,WD_RIGHT,p.muted);
    }
    scale_options(ui,BOX(x,y+label+(dense ? 2 : 5),width,height),v,false);
    y+=label+height+(dense ? 15 : 29);
    int box=dense ? 95 : 98;
    wd_fill(c,BOX(x,y,width,box),12,p.panel);
    wd_border(c,BOX(x,y,width,box),12,p.line,1);
    int bw=page->output ? 202 : page->thread ? 125 : 163;
    int bx=right-bw-pad,available=bx-x-pad-12;
    bool replace=page->output && ui_lists_can_replace(ui);
    bool save_as=valid && !large && !v->missing && !page->thread && !replace;
    bool stack=save_as && width<726;
    if (save_as && !stack) available-=165;
    if (page->thread) {
        LONG progress=InterlockedCompareExchange(&page->work->progress,0,0);
        LONG frames=InterlockedCompareExchange(&page->work->frames,0,0);
        if (page->work->sample) {
            wd_text(c,BOX(x+pad,y,width-2*pad,box),L"Закрываем просмотр…",14,WD_NORMAL,WD_LEFT,p.muted);
            return;
        }
        swprintf(text,WD_LEN(text),L"Обработка   ·   %ld %%",progress/10);
        wd_text(c,BOX(x+pad,y+9,available,26),page->stopping ? L"Остановка…" :
                progress>=990 ? L"Проверка копии…" : text,15,WD_BOLD,WD_LEFT,p.ink);
        wd_fill(c,BOX(x+pad,y+43,available,6),3,p.soft);
        if (progress>0) wd_fill(c,BOX(x+pad,y+43,MulDiv(available,progress,1000),6),3,p.blue);
        swprintf(text,WD_LEN(text),L"Готово кадров   ·   %ld",frames);
        wd_text(c,BOX(x+pad,y+57,available,25),text,13,WD_NORMAL,WD_LEFT,p.muted);
        if (!page->stopping) button(ui,UI_SCALE_CANCEL,BOX(bx,y+box/2-21,bw,42),0,L"Отменить",false);
        return;
    }
    bool cancelled=page->error==HRESULT_FROM_WIN32(ERROR_CANCELLED);
    const WCHAR *title=L"Создать отдельный MP4";
    const WCHAR *note=L"Исходный файл сохранится.";
    unsigned ink=p.ink;
    if (page->output) {
        ink=p.ok;
        title=page->cached ? L"Копия уже есть" : L"Копия готова";
        if (replace) {
            swprintf(text,WD_LEN(text),L"Шаг %d   ·   Время и масштаб сохранятся.",page->step+1);
            note=narrow ? L"Настройки шага сохранятся." : text;
        } else if (page->playlist) note=narrow ? L"Проверьте плейлист." : L"Плейлист изменился. Копия доступна в библиотеке.";
        else note=narrow ? L"Видео в библиотеке." : L"Видео можно применить или добавить в плейлист.";
    } else if (v->missing || !valid || large) {
        title=v->missing ? L"Нет доступа к видео" : !duration_ok ? L"Нужен ролик до часа" :
              large ? L"Копия больше 4 ГиБ" : L"Нет размера для увеличения";
        note=v->missing ? L"Проверьте путь к файлу." : L"Выберите другой размер или ролик.";
        ink=p.danger;
    } else if (cancelled) {
        title=L"Обработка отменена";
        note=L"Можно запустить ещё раз.";
    } else if (FAILED(page->error)) {
        title=L"Копия не создана";
        note=page->error==HRESULT_FROM_WIN32(ERROR_DISK_FULL) ? L"Недостаточно места на диске." :
             page->error==HRESULT_FROM_WIN32(ERROR_FILE_EXISTS) ||
             page->error==HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS) ? L"Имя занято. Выберите другое." :
             page->error==E_INVALIDARG ? L"Выберите новый MP4 на локальном диске." :
             page->error==WD_E_TOO_BIG ? L"Уменьшите размер видео." : wd_error(page->error);
        ink=p.danger;
    } else {
        swprintf(text,WD_LEN(text),L"MP4   ·   H.264   ·   около %.1f МиБ",bytes/1048576.);
        title=text;
        if (!narrow) note=L"Исходник сохранится. Обработка выполняется один раз.";
    }
    wd_text(c,BOX(x+pad,y+box/2-29,available,28),title,narrow ? 14 : 16,WD_BOLD,WD_LEFT,ink);
    wd_text(c,BOX(x+pad,y+box/2+3,available,25),note,13,WD_NORMAL,WD_LEFT,p.muted);
    WdRect primary=stack ? BOX(bx,y+6,bw,38) : BOX(bx,y+box/2-21,bw,42);
    if (page->output) {
        if (replace && wd_find_item(ui,page->output)) {
            button(ui,UI_SCALE_USE,BOX(bx,y+6,bw,38),0,L"Использовать в шаге",true);
            button(ui,UI_SCALE_RESULT,BOX(bx,y+box-44,bw,38),0,L"Открыть в библиотеке",false);
        } else if (wd_find_item(ui,page->output))
            button(ui,UI_SCALE_RESULT,primary,0,L"Открыть в библиотеке",true);
        else button(ui,UI_SCALE_START,primary,0,L"Добавить в библиотеку",true);
    }
    else if (valid && !large && !v->missing)
        button(ui,UI_SCALE_START,primary,0,L"Создать копию",true);
    if (save_as) button(ui,UI_SCALE_SAVE_AS,stack ? BOX(bx,y+box-44,bw,38) : BOX(bx-165,y+box/2-21,155,42),
                        0,page->output ? L"Новая копия…" : L"Сохранить как…",false);
}

static void footer(Library *ui,int top)
{
    Palette p=ui->colors;
    WdCanvas *c=ui->draw;
    int w=ui->width;
    WdScreen *s=wd_screen(ui);
    WdItem *active=s ? wd_find_item(ui,s->asset.id) : nullptr;
    wd_fill(c,BOX(0,top,w,ui->height-top),0,p.panel);
    wd_fill(c,BOX(0,top,w,1),0,p.line);
    int x=24;
    if (ui->batch) {
        WCHAR state[100];
        swprintf(state,WD_LEN(state),L"Добавление файлов    %ld из %d",ui->batch->progress,ui->batch->count);
        wd_text(c,BOX(x,top+7,w-206,30),state,14,WD_BOLD,WD_LEFT,p.ink);
        wd_fill(c,BOX(x,top+45,w-214,5),2,p.line);
        wd_fill(c,BOX(x,top+45,MulDiv(w-214,ui->batch->progress,ui->batch->count),5),2,p.blue);
        button(ui,UI_STOP_IMPORT,BOX(w-158,top+14,134,39),0,L"Остановить",false);
        return;
    }
    if (active) picture(ui,active->id,BOX(x,top+14,64,39),6);
    else {
        wd_fill(c,BOX(x,top+14,64,39),7,p.soft);
        wd_glyph(c,BOX(x,top+14,64,39),MONITOR,19,p.muted);
    }
    x+=79;
    WCHAR line[640],name[WD_TITLE];
    swprintf(line,WD_LEN(line),L"Экран %d   ·   %ls",ui->index+1,active ? wd_title(active,name) : L"Фон Windows");
    bool paused=ui->status.manual!=WD_AUTO || ui->status.safe;
    bool error=s && FAILED(s->error);
    const WCHAR *label=ui->status.safe ? L"Безопасный запуск" : error ? wd_error(s->error) :
        s && s->pending && s->reason!=WD_STARTING ? L"Смена ожидает возобновления" :
        s && s->reason==WD_OK ? (active && active->kind==WD_VIDEO ? L"Воспроизводится" : L"Установлено") :
        s && s->reason!=WD_EMPTY ? wd_reason(s->reason) : L"Обои не выбраны";
    WCHAR step[80];
    if (s && s->playlist && s->reason==WD_OK && !error) {
        swprintf(step,WD_LEN(step),L"Плейлист   ·   Шаг %u из %u%ls",s->position,s->steps,
                 s->ended && s->steps>1 ? L"   ·   Показ завершён" : L"");
        label=step;
    }
    int pause_w=paused ? 145 : 111;
    int px=w-pause_w-74;
    int limit=px;
    if (ui->scale.thread && !ui->scale.work->sample && !ui->scale.visible) {
        int width=ui->width<650 ? 76 : 142;
        LONG progress=InterlockedCompareExchange(&ui->scale.work->progress,0,0);
        WCHAR progress_text[60];
        swprintf(progress_text,WD_LEN(progress_text),width<100 ? L"%ld %%" : L"Апскейл   ·   %ld %%",progress/10);
        limit-=width+10;
        button(ui,UI_SCALE_PROGRESS,BOX(limit-46,top+14,width,39),0,progress_text,false);
    }
    wd_text(c,BOX(x,top+8,limit-x-56,26),line,14,WD_BOLD,WD_LEFT,p.ink);
    unsigned dot=error ? p.danger : s && s->reason==WD_OK ? p.ok : s && s->reason!=WD_EMPTY ? 0xf0a320 : p.faint;
    wd_fill(c,BOX(x+1,top+43,7,7),4,dot);
    wd_text(c,BOX(x+15,top+34,limit-x-64,24),label,13,WD_NORMAL,WD_LEFT,error ? p.danger : p.muted);
    icon(ui,UI_NEXT,BOX(px-49,top+14,39,39),NEXT,16,L"Следующие обои",false);
    button(ui,UI_PAUSE,BOX(px,top+14,pause_w,39),paused ? PLAY : PAUSE,paused ? L"Продолжить" : L"Пауза",false);
    icon(ui,UI_MENU,BOX(w-60,top+14,39,39),MORE,18,L"Управление",false);
}

void wd_library_draw(Library *ui)
{
    ui->action_count=0;
    ui->about_icon=(WdRect){};
    ui->thumb=(WdRect){};
    ui->search_box=(WdRect){};
    ui->compact=ui->width<840 || ui->height<610;
    int bottom=ui->height-67;
    int side=ui->width>1280 ? 369 : ui->width<1000 ? 300 : 339;
    int left=ui->compact ? ui->width : ui->width-side;
    header(ui);
    if (ui->scale.visible) scale_view(ui,bottom);
    else if (ui->layouts) layouts_view(ui,bottom);
    else if (ui->playlists) playlist_view(ui,bottom);
    else if (ui->settings) settings_view(ui,bottom);
    else if (ui->compact && ui->details && wd_selected(ui)) inspector(ui,0,bottom);
    else {
        toolbar(ui,left);
        grid(ui,left,bottom);
        if (!ui->compact) inspector(ui,left,bottom);
    }
    footer(ui,bottom);
    const Action *focus=wd_action(ui,ui->focus);
    if (focus && focus->bounds.h>0 && focus->id!=UI_SEARCH)
        wd_border(ui->draw,inset(focus->bounds,2),7,ui->colors.ink,1.5f);
    if (ui->toast[0]) {
        int width=ui->width>760 ? 638 : ui->width-48;
        WdRect r=BOX((ui->width-width)/2,bottom-60,width,45);
        wd_fill(ui->draw,r,10,ui->is_error ? 0xa92e41 : 0x18263f);
        wd_glyph(ui->draw,BOX(r.x+10,r.y,30,r.h),ui->is_error ? INFO : CHECK,16,WHITE);
        wd_text(ui->draw,BOX(r.x+46,r.y,r.w-60,r.h),ui->toast,14,WD_NORMAL,WD_LEFT,WHITE);
    }
}
