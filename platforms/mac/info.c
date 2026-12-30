#include "desk.h"
#include "updates.h"
#include "update.h"

static struct {
    Obj about,settings,mode,note,result,action,accept,cancel,later;
} panel;

static void attach(Obj parent,Obj item,Box position)
{
    A1(void,item,"setFrame:",Box,position);
    PUT(parent,"addSubview:",item);
}

static Obj text(Obj parent,const char *label,Box rect,double size,bool bold)
{
    Obj field=A1(Obj,CLS("NSTextField"),"wrappingLabelWithString:",Obj,wd_string(label));
    PUT(field,"setFont:",A1(Obj,CLS("NSFont"),bold ? "boldSystemFontOfSize:" : "systemFontOfSize:",double,size));
    if (size<=12) PUT(field,"setTextColor:",GET(CLS("NSColor"),"secondaryLabelColor"));
    attach(parent,field,rect);
    return field;
}

static Obj button(Obj parent,const char *title,long tag,Box rect)
{
    Obj item=A3(Obj,CLS("NSButton"),"buttonWithTitle:target:action:",Obj,wd_string(title),
                Obj,mac.delegate,Sel,SEL("command:"));
    A1(void,item,"setTag:",long,tag);
    attach(parent,item,rect);
    return item;
}

static Obj content(Obj root)
{
    Obj view=NEW("NSView");
    attach(root,view,box(0,0,532,354));
    wd_drop(view);
    return view;
}

static void create_panel(void)
{
    mac.info_window=mac_window(box(0,0,532,426),1|2,"WallpaperDesk");
    Obj root=GET(mac.info_window,"contentView");
    text(root,"WallpaperDesk",box(24,374,212,34),24,true);
    button(root,"О программе",ABOUT,box(241,373,131,34));
    button(root,"Обновления",UPDATES,box(374,373,139,34));

    Obj about=panel.about=content(root);
    text(about,"Версия " WD_VERSION "   ·   macOS   ·   C23",box(24,317,488,24),15,true);
    text(about,"Фото, видео и плейлисты для рабочего стола. Подготовьте увеличенную копию ролика один раз и выбирайте её в редакторе.",
         box(24,234,488,72),14,false);
    text(about,"Разработчик",box(24,200,163,22),14,false);
    button(about,"KodKalcor",VISIT_AUTHOR,box(197,194,312,34));
    text(about,"Издатель",box(24,157,163,22),14,false);
    button(about,"VARNETH INTERACTIVE",VISIT_PUBLISHER,box(197,151,312,34));
    text(about,"© 2026 KodKalcor   ·   Лицензия MIT",box(24,98,480,22),13,false);
    button(about,"Исходный код и лицензия",VISIT_CODE,box(19,23,243,36));
    button(about,"Перейти к обновлениям",UPDATES,box(265,23,245,36));

    Obj settings=panel.settings=content(root);
    text(settings,"Установлена версия " WD_VERSION,box(24,317,490,24),15,true);
    Box mode=box(19,272,494,34);
    panel.mode=A2(Obj,GET(CLS("NSPopUpButton"),"alloc"),"initWithFrame:pullsDown:",Box,mode,bool,false);
    const char *names[]={"Спрашивать перед скачиванием и установкой","Автоматическое скачивание","Только вручную"};
    static_assert(sizeof(names)/sizeof(*names)==WD_UPDATE_COUNT);
    for (int i=0;i<WD_UPDATE_COUNT;i++) PUT(panel.mode,"addItemWithTitle:",wd_string(names[i]));
    PUT(panel.mode,"setTarget:",mac.delegate);
    A1(void,panel.mode,"setAction:",Sel,SEL("command:"));
    A1(void,panel.mode,"setTag:",long,CHANGE_MODE);
    attach(settings,panel.mode,mode);
    wd_drop(panel.mode);
    panel.note=text(settings,"",box(24,218,484,46),12,false);
    panel.result=text(settings,"",box(24,112,484,96),14,false);
    panel.accept=button(settings,"Подтвердить",APPROVE_UPDATE,box(19,70,240,34));
    panel.cancel=button(settings,"Отмена",REJECT_UPDATE,box(267,70,242,34));
    button(settings,"История версий",VISIT_RELEASES,box(19,20,165,36));
    panel.later=button(settings,"Позже",SKIP_UPDATE,box(190,20,110,36));
    panel.action=button(settings,"Проверить сейчас",GET_UPDATE,box(302,20,209,36));
    ACTION(mac.info_window,"center");
}

static void display(const WdUpdateView *view,const char *path)
{
    PUT(mac.updates,"setTitle:",wd_string(view->available ? "Есть обновление" : "Обновления"));
    if (!mac.info_window) return;
    A1(void,panel.mode,"selectItemAtIndex:",long,view->mode);
    FLAG(panel.mode,"setEnabled:",!view->busy && !view->confirming);
    PUT(panel.note,"setStringValue:",wd_string(view->description));
    PUT(panel.result,"setStringValue:",wd_string(view->status));
    PUT(panel.action,"setTitle:",wd_string(view->action));
    PUT(panel.accept,"setTitle:",wd_string(view->accept));
    FLAG(panel.action,"setEnabled:",!view->confirming);
    FLAG(panel.later,"setHidden:",!view->available || view->confirming);
    FLAG(panel.accept,"setHidden:",!view->confirming);
    FLAG(panel.cancel,"setHidden:",!view->confirming);
    if (view->confirming) (void)A1(bool,mac.info_window,"makeFirstResponder:",Obj,panel.cancel);
    if (path && A0(bool,mac.info_window,"isVisible") && !A0(bool,panel.settings,"isHidden")) {
        bool ok=A1(bool,GET(CLS("NSWorkspace"),"sharedWorkspace"),"openURL:",Obj,wd_file_url(path));
        PUT(panel.result,"setStringValue:",wd_string(ok ?
            "Архив открыт. Закройте WallpaperDesk и замените приложение в Finder." :
            "Не удалось открыть архив. Повторите попытку или найдите файл в Finder."));
        if (!ok) {
            Obj files=A1(Obj,CLS("NSArray"),"arrayWithObject:",Obj,wd_file_url(path));
            PUT(GET(CLS("NSWorkspace"),"sharedWorkspace"),"activateFileViewerSelectingURLs:",files);
        }
    }
}

void mac_update_activity(void)
{
    if (mac.window) wd_updates_active(!mac.sleeping && !mac.screen_sleep && !mac.locked,display);
}

void mac_info_command(long command)
{
    const char *url=nullptr;
    switch (command) {
    case ABOUT: case UPDATES:
        if (!mac.window || !A0(bool,mac.window,"isVisible")) mac_show();
        if (!mac.info_window) create_panel();
        if (!mac.info_window) return;
        wd_updates_hide();
        FLAG(panel.about,"setHidden:",command!=ABOUT);
        FLAG(panel.settings,"setHidden:",command!=UPDATES);
        wd_updates_refresh();
        PUT(mac.info_window,"makeKeyAndOrderFront:",nullptr);
        return;
    case CLOSE_INFO:
        wd_updates_hide();
        PUT(mac.info_window,"orderOut:",nullptr);
        return;
    case CHANGE_MODE: wd_updates_mode(A0(long,panel.mode,"indexOfSelectedItem")); return;
    case GET_UPDATE: wd_updates_click(WD_NOTICE_ACTION); return;
    case APPROVE_UPDATE: wd_updates_click(WD_NOTICE_ACCEPT); return;
    case REJECT_UPDATE: wd_updates_click(WD_NOTICE_CANCEL); return;
    case SKIP_UPDATE: wd_updates_click(WD_NOTICE_LATER); return;
    case VISIT_AUTHOR: url="https://github.com/KodKalcor"; break;
    case VISIT_PUBLISHER: url="https://varneth.ru/"; break;
    case VISIT_CODE: url="https://github.com/KodKalcor/WallpaperDesk/blob/main/LICENSE"; break;
    case VISIT_RELEASES: url=WD_RELEASES_URL; break;
    default: return;
    }
    Obj target=A1(Obj,CLS("NSURL"),"URLWithString:",Obj,wd_string(url));
    if (!A1(bool,GET(CLS("NSWorkspace"),"sharedWorkspace"),"openURL:",Obj,target))
        mac_error("Не удалось открыть ссылку. Проверьте настройки браузера.");
}
