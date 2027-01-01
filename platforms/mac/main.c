#include "desk.h"
#include "release.h"
#include "updates.h"
#include "export.h"
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

MacApp mac;
enum {
    WINDOW_TITLED=1, WINDOW_CLOSABLE=2, WINDOW_MINI=4, WINDOW_RESIZABLE=8,
    ALL_SPACES=1, STATIONARY=16, IGNORES_CYCLE=64, WINDOW_VISIBLE=2,
    DESKTOP_LEVEL_KEY=2
};

const char *mac_file(Obj url)
{
    if (!A0(bool,url,"isFileURL")) return nullptr;
    return A0(const char *,GET(url,"path"),"fileSystemRepresentation");
}

Obj mac_screen(int index)
{
    Obj screens=GET(CLS("NSScreen"),"screens");
    if (index<1) index=1;
    return index<=A0(long,screens,"count") ? A1(Obj,screens,"objectAtIndex:",long,index-1) : nullptr;
}

static unsigned display_id(Obj screen)
{
    Obj device=GET(screen,"deviceDescription");
    Obj number=A1(Obj,device,"objectForKey:",Obj,wd_string("NSScreenNumber"));
    return A0(unsigned,number,"unsignedIntValue");
}

Obj mac_window(Box rect,unsigned long style,const char *name)
{
    Obj window=A4(Obj,GET(CLS("NSWindow"),"alloc"),"initWithContentRect:styleMask:backing:defer:",
        Box,rect,unsigned long,style,unsigned long,2,bool,false);
    FLAG(window,"setReleasedWhenClosed:",false);
    PUT(window,"setTitle:",wd_string(name));
    PUT(window,"setDelegate:",mac.delegate);
    return window;
}

void mac_error(const char *reason)
{
    if (!mac.interactive) { fprintf(stderr,"WallpaperDesk: %s\n",reason); return; }
    Obj alert=NEW("NSAlert");
    PUT(alert,"setMessageText:",wd_string("WallpaperDesk"));
    PUT(alert,"setInformativeText:",wd_string(reason));
    (void)A0(long,alert,"runModal");
    wd_drop(alert);
}

static void stop(MacHost *host)
{
    if (!host || !host->window) return;
    if (mac.last==host) mac.last=nullptr;
    Obj window=host->window;
    host->window=nullptr;
    stage_clear(&host->stage);
    host->stage.root=nullptr;
    PUT(window,"setDelegate:",nullptr);
    PUT(window,"orderOut:",nullptr);
    ACTION(window,"close");
    ACTION(window,"autorelease");
    host->manual=host->missing=false;
    host->display=0;
}

static void (*appearance_super)(Obj,Sel);

static bool dark_appearance(Obj view)
{
    Obj choices[]={wd_constant("NSAppearanceNameAqua"),wd_constant("NSAppearanceNameDarkAqua")};
    if (!choices[0] || !choices[1]) return false;
    Obj names=A2(Obj,CLS("NSArray"),"arrayWithObjects:count:",const Obj *,choices,unsigned long,2);
    Obj match=A1(Obj,GET(view,"effectiveAppearance"),"bestMatchFromAppearancesWithNames:",Obj,names);
    return A1(bool,match,"isEqualToString:",Obj,choices[1]);
}

static void appearance_changed(Obj view,Sel selector)
{
    appearance_super(view,selector);
    Obj window=GET(view,"window");
    if (!window) return;
    for (int i=0;i<=WD_MAX_OUTPUTS;i++) {
        MacHost *host=&mac.hosts[i];
        if (host->window==window && host->stage.options.plan.trigger==WD_ON_THEME) {
            stage_appearance(&host->stage,dark_appearance(view));
            break;
        }
    }
}

static void activity(MacHost *host)
{
    if (!host || !host->window) return;
    bool awake=!host->missing && !mac.sleeping && !mac.screen_sleep && !mac.locked;
    bool visible=awake && !host->manual;
    if (visible && host->stage.options.auto_pause)
        visible=(A0(unsigned long,host->window,"occlusionState")&WINDOW_VISIBLE)!=0;
    stage_activity(&host->stage,visible,awake && host->manual);
}

static void update_size(MacHost *host)
{
    Obj view=GET(host->window,"contentView");
    Box frame=wd_box(view,"bounds");
    stage_size(&host->stage,frame.size.w,frame.size.h,A0(double,host->window,"backingScaleFactor"));
}

static void report(Stage *stage,int index)
{
    MacHost *host=(MacHost *)((char *)stage - offsetof(MacHost,stage));
    if (index<0) {
        mac_info("Файлы недоступны или формат не поддерживается");
        if (!stage->front || !stage->front->ready) stop(host);
        if (!mac.interactive && !mac.window) { fputs("Playback failed\n",stderr); exit(1); }
        return;
    }
    const char *path=stage->options.plan.paths[index];
    const char *leaf=strrchr(path,'/');
    char description[1536];
    snprintf(description,sizeof(description),"%s  ·  %d / %u  ·  %s",
             host->preview ? "Просмотр" : "Показ",index+1,stage->options.plan.deck.count,leaf ? leaf+1 : path);
    if (stage->options.verbose) fprintf(stderr,"%s\n",description);
    mac_info(description);
    PUT(mac.status_icon,"setToolTip:",wd_string(description));
    if (host->preview) PUT(host->window,"setTitle:",wd_string(description));
}

static MacHost *choose(unsigned number,bool preview)
{
    if (preview) return &mac.hosts[WD_MAX_OUTPUTS];
    MacHost *free_host=nullptr;
    for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) {
        MacHost *host=&mac.hosts[i];
        if (host->window && host->display==number) return host;
        if (!host->window && !free_host) free_host=host;
    }
    return free_host;
}

static void sound(MacHost *chosen,int level)
{
    if (!chosen) return;
    if (level>0) {
        for (unsigned i=0;i<=WD_MAX_OUTPUTS;i++) {
            MacHost *other=&mac.hosts[i];
            if (other!=chosen && other->window) stage_volume(&other->stage,0);
        }
    }
    stage_volume(&chosen->stage,level);
}

void mac_select_screen(int screen)
{
    MacHost *chosen=choose(display_id(mac_screen(screen)),false);
    mac.last=chosen && chosen->window ? chosen : nullptr;
}

void mac_audio(int volume)
{
    Obj screen=mac_screen(mac.draft.screen);
    MacHost *host=choose(display_id(screen),false);
    if (mac.last && mac.last->preview) host=mac.last;
    if (host && host->window) sound(host,volume);
}

bool mac_execute(WdOptions *source,bool preview)
{
    Obj screen=mac_screen(source->screen);
    if (!screen || !wd_steps_valid(source->plan.deck.steps,source->plan.deck.count,source->plan.mode)) return false;
    unsigned number=display_id(screen);
    MacHost *host=choose(number,preview);
    if (!host || !number) return false;
    if (!preview) stop(&mac.hosts[WD_MAX_OUTPUTS]);
    host->display=number;
    host->preview=preview;
    host->manual=host->missing=false;
    if (!host->window) {
        Box frame=wd_box(screen,"frame");
        if (preview) {
            double w=frame.size.w<1000 ? frame.size.w*0.75 : 896;
            frame=box(frame.origin.x+(frame.size.w-w)*0.5,
                      frame.origin.y+(frame.size.h-w*9/16)*0.5,w,w*9/16);
        }
        unsigned long style=preview ? WINDOW_TITLED|WINDOW_CLOSABLE|WINDOW_MINI|WINDOW_RESIZABLE : 0;
        Obj window=mac_window(frame,style,"WallpaperDesk");
        if (!window) return false;
        host->window=window;
        FLAG(window,"setOpaque:",true);
        PUT(window,"setBackgroundColor:",GET(CLS("NSColor"),"blackColor"));
        if (!preview) {
            FLAG(window,"setHasShadow:",false);
            FLAG(window,"setIgnoresMouseEvents:",true);
            FLAG(window,"setCanHide:",false);
            FLAG(window,"setMovable:",false);
            FLAG(window,"setExcludedFromWindowsMenu:",true);
            A1(void,window,"setLevel:",long,(long)oc.level(DESKTOP_LEVEL_KEY)+1);
            A1(void,window,"setCollectionBehavior:",unsigned long,ALL_SPACES|STATIONARY|IGNORES_CYCLE);
            A2(void,window,"setFrame:display:",Box,frame,bool,true);
        }
        Obj view=A1(Obj,GET(CLS("WallpaperDeskSurface"),"alloc"),"initWithFrame:",Box,
                    wd_box(GET(window,"contentView"),"bounds"));
        if (!view) { stop(host); return false; }
        PUT(window,"setContentView:",view);
        wd_drop(view); // NSWindow retains its content view.
        FLAG(view,"setWantsLayer:",true);
        stage_open(&host->stage,GET(view,"layer"),report);
        update_size(host);
    }
    if (preview) PUT(host->window,"makeKeyAndOrderFront:",nullptr);
    else ACTION(host->window,"orderFrontRegardless");
    mac.last=host;
    int level=source->volume;
    if (source->plan.trigger==WD_ON_THEME)
        source->plan.deck.dark=dark_appearance(GET(host->window,"contentView"));
    if (!stage_apply(&host->stage,source)) return false;
    sound(host,level);
    activity(host);
    return true;
}

bool mac_system_photo(const char *path,int number)
{
    Obj screen=mac_screen(number),file=wd_file_url(path),error=nullptr;
    if (!screen || !file) return false;
    Obj workspace=GET(CLS("NSWorkspace"),"sharedWorkspace");
    bool applied=A4(bool,workspace,"setDesktopImageURL:forScreen:options:error:",Obj,file,Obj,screen,
                    Obj,GET(CLS("NSDictionary"),"dictionary"),Obj *,&error);
    if (applied) stop(choose(display_id(screen),false));
    return applied;
}

static void screens_changed(Obj self,Sel selector,Obj note)
{
    (void)self; (void)selector; (void)note;
    for (unsigned i=0;i<WD_MAX_OUTPUTS;i++) {
        MacHost *host=&mac.hosts[i];
        if (!host->window) continue;
        Obj screen=nullptr;
        for (int j=1;(screen=mac_screen(j));j++) if (display_id(screen)==host->display) break;
        host->missing=!screen;
        if (screen) {
            A2(void,host->window,"setFrame:display:",Box,wd_box(screen,"frame"),bool,true);
            update_size(host);
            ACTION(host->window,"orderFrontRegardless");
        } else PUT(host->window,"orderOut:",nullptr);
        activity(host);
    }
    if (mac.window) mac_displays();
}

static void window_event(Obj self,Sel selector,Obj note)
{
    (void)self;
    Obj window=GET(note,"object");
    if (window && window==mac.proof_window) {
        if (selector==SEL("windowDidChangeBackingProperties:")) mac_command(COMPARE_MOVE);
        return;
    }
    for (unsigned i=0;i<=WD_MAX_OUTPUTS;i++) {
        MacHost *host=&mac.hosts[i];
        if (!window || window!=host->window || !host->stage.root) continue;
        if (selector==SEL("windowDidResize:") || selector==SEL("windowDidChangeBackingProperties:")) update_size(host);
        activity(host);
        return;
    }
}

static bool close_window(Obj self,Sel selector,Obj window)
{
    (void)self; (void)selector;
    if (window==mac.proof_window) mac_command(COMPARE_CLOSE);
    else if (window==mac.info_window) mac_info_command(CLOSE_INFO);
    else if (window==mac.window) {
        if (mac.proof_window) mac_command(COMPARE_CLOSE);
        mac_info_command(CLOSE_INFO);
        PUT(window,"orderOut:",nullptr);
        (void)A1(bool,mac.app,"setActivationPolicy:",long,1);
    } else {
        for (unsigned i=0;i<=WD_MAX_OUTPUTS;i++) if (window==mac.hosts[i].window) {
            stop(&mac.hosts[i]);
            if (!mac.interactive && !mac.window) PUT(mac.app,"terminate:",nullptr);
        }
    }
    return false;
}

static void global_event(Obj self,Sel selector,Obj note)
{
    if (!A0(bool,CLS("NSThread"),"isMainThread")) {
        A3(void,self,"performSelectorOnMainThread:withObject:waitUntilDone:",Sel,selector,Obj,note,bool,false);
        return;
    }
    if (selector==SEL("sleep:")) mac.sleeping=true;
    if (selector==SEL("wake:")) mac.sleeping=false;
    if (selector==SEL("dark:")) mac.screen_sleep=true;
    if (selector==SEL("light:")) mac.screen_sleep=false;
    if (selector==SEL("lock:")) mac.locked=true;
    if (selector==SEL("unlock:")) mac.locked=false;
    if (selector!=SEL("ended:") && selector!=SEL("failed:")) mac_update_activity();
    for (unsigned i=0;i<=WD_MAX_OUTPUTS;i++) {
        MacHost *host=&mac.hosts[i];
        if (!host->window) continue;
        if (selector==SEL("ended:") || selector==SEL("failed:"))
            stage_end(&host->stage,GET(note,"object"),selector==SEL("failed:"));
        else if (selector==SEL("clock:")) stage_clock(&host->stage);
        else activity(host);
    }
}

static MacHost *focused(void)
{
    if (mac.last && mac.last->window) return mac.last;
    if (mac.window && A0(bool,mac.window,"isVisible")) return nullptr;
    for (unsigned i=0;i<=WD_MAX_OUTPUTS;i++) if (mac.hosts[i].window) return &mac.hosts[i];
    return nullptr;
}

static void control(long code)
{
    MacHost *host=focused();
    if (code==QUIT || code==STOP_ALL) {
        for (unsigned i=0;i<=WD_MAX_OUTPUTS;i++) stop(&mac.hosts[i]);
        if (code==QUIT) PUT(mac.app,"terminate:",nullptr);
        mac_info("Показ остановлен");
        return;
    }
    if (code==EDITOR) { mac_show(); return; }
    if (!host) return;
    if (code==STOP) { stop(host); mac_info("Показ остановлен"); return; }
    if (code==MUTE) {
        int level=host->stage.options.volume ? 0 : mac.draft.volume;
        sound(host,level);
        mac_info(level ? "Звук включён" : "Уровень звука — 0");
    } else if (code==PAUSE) {
        host->manual=!host->manual;
        activity(host);
        mac_info(host->manual ? "Пауза" : "Показ возобновлён");
    } else if (code==NEXT || code==PREVIOUS) {
        host->manual=false;
        activity(host);
        stage_move(&host->stage,code==NEXT ? 1 : -1);
    }
}

static void clicked(Obj self,Sel selector,Obj sender)
{
    (void)self; (void)selector;
    long code=A0(long,sender,"tag");
    if (code>=ABOUT && code<=CLOSE_INFO) { mac_info_command(code); return; }
    switch (code) {
        case EDITOR: case NEXT: case PREVIOUS: case MUTE: case PAUSE: case QUIT: case STOP: case STOP_ALL:
            control(code);
            break;
        default: mac_command(code); break;
    }
}

static void from_signal(void *context)
{
    Obj pool=NEW("NSAutoreleasePool");
    control((long)(intptr_t)context);
    wd_drop(pool);
}

static void monitor_signal(int number,long command)
{
    signal(number,SIG_IGN);
    dispatch_source_t source=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,(uintptr_t)number,0,dispatch_get_main_queue());
    if (!source) return;
    dispatch_set_context(source,(void *)(intptr_t)command);
    dispatch_source_set_event_handler_f(source,from_signal);
    dispatch_resume(source);
}

static void menu_entry(Obj menu,const char *title,const char *key,long code,const char *action)
{
    Obj item=A3(Obj,menu,"addItemWithTitle:action:keyEquivalent:",Obj,wd_string(title),
                Sel,action ? SEL(action) : nullptr,Obj,wd_string(key));
    if (code) {
        PUT(item,"setTarget:",mac.delegate);
        A1(void,item,"setTag:",long,code);
    }
}

static void menus(void)
{
    Obj bar=NEW("NSMenu"),application=NEW("NSMenu"),edit=NEW("NSMenu");
    Obj first=NEW("NSMenuItem"),second=NEW("NSMenuItem");
    PUT(first,"setSubmenu:",application);
    PUT(edit,"setTitle:",wd_string("Правка"));
    PUT(second,"setSubmenu:",edit);
    PUT(bar,"addItem:",first);
    PUT(bar,"addItem:",second);
    PUT(mac.app,"setMainMenu:",bar);
    menu_entry(application,"О программе","",ABOUT,"command:");
    menu_entry(application,"Обновления…","",UPDATES,"command:");
    PUT(application,"addItem:",GET(CLS("NSMenuItem"),"separatorItem"));
    menu_entry(application,"Редактор","o",EDITOR,"command:");
    menu_entry(application,"Закрыть окно","w",0,"performClose:");
    menu_entry(application,"Завершить WallpaperDesk","q",QUIT,"command:");
    menu_entry(edit,"Отменить","z",0,"undo:");
    menu_entry(edit,"Вырезать","x",0,"cut:");
    menu_entry(edit,"Скопировать","c",0,"copy:");
    menu_entry(edit,"Вставить","v",0,"paste:");
    menu_entry(edit,"Выделить всё","a",0,"selectAll:");
    Obj statusbar=GET(CLS("NSStatusBar"),"systemStatusBar");
    mac.status=wd_keep(A1(Obj,statusbar,"statusItemWithLength:",double,-1.0));
    mac.status_icon=GET(mac.status,"button");
    PUT(mac.status_icon,"setTitle:",wd_string("WallpaperDesk"));
    Obj menu=NEW("NSMenu");
    menu_entry(menu,"Редактор…","",EDITOR,"command:");
    menu_entry(menu,"О программе","",ABOUT,"command:");
    menu_entry(menu,"Обновления…","",UPDATES,"command:");
    PUT(menu,"addItem:",GET(CLS("NSMenuItem"),"separatorItem"));
    menu_entry(menu,"Пауза / Продолжить","",PAUSE,"command:");
    menu_entry(menu,"Предыдущий шаг","",PREVIOUS,"command:");
    menu_entry(menu,"Следующий шаг","",NEXT,"command:");
    menu_entry(menu,"Звук вкл. / выкл.","",MUTE,"command:");
    menu_entry(menu,"Остановить все экраны","",STOP_ALL,"command:");
    PUT(menu,"addItem:",GET(CLS("NSMenuItem"),"separatorItem"));
    menu_entry(menu,"Выйти","",QUIT,"command:");
    PUT(mac.status,"setMenu:",menu);
    wd_drop(menu);
    wd_drop(first); wd_drop(second); wd_drop(bar); wd_drop(application); wd_drop(edit);
}

static void launched(Obj self,Sel selector,Obj note)
{
    (void)selector; (void)note;
    mac.center=GET(CLS("NSNotificationCenter"),"defaultCenter");
    Obj workspace=GET(GET(CLS("NSWorkspace"),"sharedWorkspace"),"notificationCenter");
    wd_watch(mac.center,self,"AVPlayerItemDidPlayToEndTimeNotification","ended:",nullptr);
    wd_watch(mac.center,self,"AVPlayerItemFailedToPlayToEndTimeNotification","failed:",nullptr);
    wd_watch(mac.center,self,"NSSystemClockDidChangeNotification","clock:",nullptr);
    wd_watch(mac.center,self,"NSSystemTimeZoneDidChangeNotification","clock:",nullptr);
    wd_watch(workspace,self,"NSWorkspaceWillSleepNotification","sleep:",nullptr);
    wd_watch(workspace,self,"NSWorkspaceDidWakeNotification","wake:",nullptr);
    wd_watch(workspace,self,"NSWorkspaceScreensDidSleepNotification","dark:",nullptr);
    wd_watch(workspace,self,"NSWorkspaceScreensDidWakeNotification","light:",nullptr);
    wd_watch(workspace,self,"NSWorkspaceSessionDidResignActiveNotification","lock:",nullptr);
    wd_watch(workspace,self,"NSWorkspaceSessionDidBecomeActiveNotification","unlock:",nullptr);
    monitor_signal(SIGTERM,QUIT);
    monitor_signal(SIGINT,QUIT);
    monitor_signal(SIGUSR1,NEXT);
    monitor_signal(SIGUSR2,PREVIOUS);
    monitor_signal(SIGHUP,PAUSE);
    menus();
    if (mac.interactive) mac_show();
    else {
        mac.draft.volume=mac.launch.volume;
        if (!mac_execute(&mac.launch,mac.launch.backend==WD_PREVIEW)) {
            fputs("Screen or file unavailable\n",stderr);
            exit(1);
        }
    }
}

static void terminating(Obj self,Sel selector,Obj notification)
{
    (void)self; (void)selector; (void)notification;
    wd_updates_active(false,nullptr);
    mac_cancel_export();
}

static bool callback_class(void)
{
    Obj surface=wd_make_class("NSView","WallpaperDeskSurface");
    appearance_super=(void (*)(Obj,Sel))A1(Method,CLS("NSView"),"instanceMethodForSelector:",Sel,
                                              SEL("viewDidChangeEffectiveAppearance"));
    if (!surface || !appearance_super ||
        !wd_method(surface,"viewDidChangeEffectiveAppearance",(Method)appearance_changed,"v@:")) return false;
    oc.register_class(surface);
    Obj cls=wd_make_class("NSObject","WallpaperDeskDelegate");
    if (!cls || !WATCH(cls,"applicationDidFinishLaunching:",launched) ||
        !WATCH(cls,"applicationWillTerminate:",terminating) ||
        !WATCH(cls,"applicationDidChangeScreenParameters:",screens_changed) ||
        !WATCH(cls,"windowDidResize:",window_event) ||
        !WATCH(cls,"windowDidChangeBackingProperties:",window_event) ||
        !WATCH(cls,"windowDidChangeOcclusionState:",window_event) ||
        !wd_method(cls,"windowShouldClose:",(Method)close_window,"B@:@") ||
        !WATCH(cls,"command:",clicked) || !mac_editor_class(cls)) return false;
    static const char *const events[]={"ended:","failed:","sleep:","wake:","dark:","light:","lock:","unlock:","clock:"};
    for (size_t i=0;i<sizeof(events)/sizeof(*events);i++) if (!WATCH(cls,events[i],global_event)) return false;
    oc.register_class(cls);
    mac.delegate=GET(cls,"new");
    return mac.delegate!=nullptr;
}

int main(int argc,char **argv)
{
    if (argc>1 && !strcmp(argv[1],"--upscale"))
        return wd_apple_init() ? wd_export_cli(argc,argv) : 1;
    if (argc==2 && !strcmp(argv[1],"--check-updates")) {
        if (!wd_apple_init()) return 1;
        Obj pool=NEW("NSAutoreleasePool");
        int result=wd_release_cli();
        wd_drop(pool);
        return result;
    }
    wd_options_init(&mac.draft);
    wd_options_init(&mac.launch);
    mac.interactive=argc==1 || !strncmp(argv[1],"-psn_",5) || !strcmp(argv[1],"--gui");
    if (!mac.interactive) {
        int result=wd_options_parse(&mac.launch,argc,argv);
        if (result || mac.launch.check) {
            wd_plan_release(&mac.launch.plan);
            return result;
        }
    } else if (argc>2 && !strcmp(argv[1],"--gui")) {
        if (argc!=4 || strcmp(argv[2],"--playlist") || !album_open(&mac.draft,argv[3])) return 2;
    }
    if (!wd_apple_init()) return 1;
    Obj pool=NEW("NSAutoreleasePool");
    mac.app=GET(CLS("NSApplication"),"sharedApplication");
    if (!mac.app || !callback_class()) return 1;
    bool show=mac.interactive || mac.launch.backend==WD_PREVIEW;
    (void)A1(bool,mac.app,"setActivationPolicy:",long,show ? 0 : 1);
    PUT(mac.app,"setDelegate:",mac.delegate);
    ACTION(mac.app,"run");
    wd_drop(pool);
    return 0;
}
