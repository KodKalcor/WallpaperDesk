#include "mobile.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern int UIApplicationMain(int,char **,Obj,Obj);
static void (*layout_super)(Obj,Sel);
static void (*traits_super)(Obj,Sel,Obj);
Mobile ui;
Stage stage;

static bool dark_appearance(Obj controller)
{
    return A0(long,GET(controller,"traitCollection"),"userInterfaceStyle")==2;
}

static void style_changed(Obj self,Sel cmd)
{
    (void)cmd;
    if (ui.controller==self && ui.connected) stage_appearance(&stage,dark_appearance(self));
}

static void traits_changed(Obj self,Sel cmd,Obj previous)
{
    traits_super(self,cmd,previous);
    style_changed(self,cmd);
}

static void layout(Obj self,Sel cmd)
{
    layout_super(self,cmd);
    if (ui.controller==self && ui.connected) mobile_size();
}

static void report(Stage *s,int index)
{
    if (!ui.connected) return;
    if (index<0) { mobile_message("Не удалось открыть файлы. Проверьте формат."); return; }
    const char *name=s->options.plan.paths[index],*slash=strrchr(name,'/');
    char text[1200];
    snprintf(text,sizeof(text),"%d / %u   ·   %s",index+1,s->options.plan.deck.count,slash ? slash+1 : name);
    mobile_message(text);
}

void mobile_activity(void)
{
    bool visible=ui.connected && ui.active;
    stage_activity(&stage,visible && !ui.paused,visible && ui.paused);
}

void mobile_run(bool remember)
{
    WdOptions snapshot;
    wd_options_init(&snapshot);
    bool copied=album_copy(&snapshot,&ui.draft);
    if (copied && snapshot.plan.trigger==WD_ON_THEME)
        snapshot.plan.deck.dark=dark_appearance(ui.controller);
    if (!copied || !stage_apply(&stage,&snapshot)) {
        wd_plan_release(&snapshot.plan);
        mobile_message("Добавьте файлы и проверьте время шагов.");
        return;
    }
    ui.paused=false;
    mobile_activity();
    A2(void,ui.controls[PAUSE],"setTitle:forState:",Obj,wd_string("Пауза"),unsigned long,0);
    if (remember && !mobile_export(&ui.draft,path_of(ui.current)))
        mobile_message("Не удалось сохранить список для следующего запуска.");
}

static void signal_event(Obj self,Sel cmd,Obj note)
{
    if (!A0(bool,CLS("NSThread"),"isMainThread")) {
        A3(void,self,"performSelectorOnMainThread:withObject:waitUntilDone:",Sel,cmd,Obj,note,bool,false);
        return;
    }
    if (!ui.connected || self!=ui.delegate) return;
    if (cmd==SEL("clock:")) stage_clock(&stage);
    else stage_end(&stage,GET(note,"object"),cmd==SEL("failed:"));
}

static void connect_scene(Obj self,Sel cmd,Obj scene,Obj session,Obj options)
{
    (void)cmd; (void)session; (void)options;
    if (ui.connected || !A1(bool,scene,"isKindOfClass:",Obj,CLS("UIWindowScene"))) return;
    ui.scene=scene;
    ui.delegate=self;
    ui.window=A1(Obj,GET(CLS("UIWindow"),"alloc"),"initWithWindowScene:",Obj,scene);
    ui.controller=NEW("WallpaperDeskController");
    if (!traits_super) {
        Obj traits=A1(Obj,CLS("NSArray"),"arrayWithObject:",Obj,CLS("UITraitUserInterfaceStyle"));
        (void)A3(Obj,ui.controller,"registerForTraitChanges:withTarget:action:",
                 Obj,traits,Obj,ui.controller,Sel,SEL("wallpaperStyleChanged"));
    }
    ui.root=GET(ui.controller,"view");
    ui.documents=wd_keep(child_path(oc.home(),"Documents"));
    ui.current=wd_keep(child_path(oc.home(),"Library/current.wdlist"));
    ui.examples=wd_keep(child_path(GET(GET(CLS("NSBundle"),"mainBundle"),"resourcePath"),"examples"));
    wd_options_init(&ui.draft);
    Obj defaults=GET(CLS("NSUserDefaults"),"standardUserDefaults");
    long volume=A1(long,defaults,"integerForKey:",Obj,wd_string("volume"));
    if (volume>0 && volume<=100) ui.draft.volume=(int)volume;
    bool saved=access(path_of(ui.current),R_OK)==0;
    bool restored=saved && mobile_import(&ui.draft,path_of(ui.current),path_of(ui.documents),path_of(ui.examples));
    if (!restored) album_open(&ui.draft,path_of(child_path(ui.examples,"Tour.wdlist")));

    Obj center=GET(CLS("NSNotificationCenter"),"defaultCenter");
    wd_watch(center,self,"AVPlayerItemDidPlayToEndTimeNotification","ended:",nullptr);
    wd_watch(center,self,"AVPlayerItemFailedToPlayToEndTimeNotification","failed:",nullptr);
    wd_watch(center,self,"NSSystemClockDidChangeNotification","clock:",nullptr);
    wd_watch(center,self,"NSSystemTimeZoneDidChangeNotification","clock:",nullptr);
    wd_watch(center,self,"UIApplicationSignificantTimeChangeNotification","clock:",nullptr);

    mobile_editor();
    stage_open(&stage,GET(ui.preview,"layer"),report);
    ui.connected=true;
    mobile_activity();
    PUT(ui.window,"setRootViewController:",ui.controller);
    ACTION(ui.window,"makeKeyAndVisible");
    mobile_size();
    mobile_refresh(0);
    if (ui.draft.plan.deck.count) mobile_run(false);
    if (saved && !restored) mobile_message("Не все файлы доступны. Открыты примеры.");
}

static void scene_event(Obj self,Sel cmd,Obj scene)
{
    if (scene!=ui.scene || !ui.connected || self!=ui.delegate) return;
    ui.active=cmd==SEL("sceneDidBecomeActive:");
    mobile_updates_active();
    mobile_activity();
    if (cmd==SEL("sceneDidEnterBackground:")) {
        mobile_scale_stop(false);
        stage_background(&stage);
    }
    if (cmd!=SEL("sceneDidDisconnect:")) return;
    mobile_scale_stop(true);
    ui.connected=false;
    PUT(GET(CLS("NSNotificationCenter"),"defaultCenter"),"removeObserver:",self);
    stage_clear(&stage);
    stage.root=nullptr;
    wd_plan_release(&ui.draft.plan);
    PUT(ui.list,"setDataSource:",nullptr);
    PUT(ui.list,"setDelegate:",nullptr);
    wd_drop(ui.documents);
    wd_drop(ui.examples);
    wd_drop(ui.current);
    wd_drop(ui.window);
    wd_drop(ui.controller);
    ui=(Mobile){};
}

static Obj scene_window(Obj self,Sel cmd)
{
    (void)cmd;
    return self==ui.delegate ? ui.window : nullptr;
}

static void change_window(Obj self,Sel cmd,Obj window)
{
    (void)cmd;
    if (self!=ui.delegate || window==ui.window) return;
    Obj old=ui.window;
    ui.window=wd_keep(window);
    wd_drop(old);
}

static bool launch(Obj self,Sel cmd,Obj app,Obj options)
{
    (void)self; (void)cmd; (void)app; (void)options;
    return true;
}

static bool interfaces(void)
{
    Obj app=wd_make_class("UIResponder","WallpaperDeskApplication");
    Obj scene=wd_make_class("UIResponder","WallpaperDeskScene");
    Obj controller=wd_make_class("UIViewController","WallpaperDeskController");
    if (!app || !scene || !controller) return false;
    // iOS 17 added observation of individual traits. On iOS 16 use the
    // UIViewController callback and preserve the superclass implementation.
    if (CLS("UITraitUserInterfaceStyle") && A1(bool,CLS("UIViewController"),"instancesRespondToSelector:",
                                             Sel,SEL("registerForTraitChanges:withTarget:action:"))) {
        if (!wd_method(controller,"wallpaperStyleChanged",(Method)style_changed,"v@:")) return false;
    } else {
        traits_super=(void (*)(Obj,Sel,Obj))A1(Method,CLS("UIViewController"),"instanceMethodForSelector:",
                                              Sel,SEL("traitCollectionDidChange:"));
        if (!traits_super || !WATCH(controller,"traitCollectionDidChange:",traits_changed)) return false;
    }
    layout_super=(void (*)(Obj,Sel))A1(Method,CLS("UIViewController"),"instanceMethodForSelector:",Sel,
                                        SEL("viewDidLayoutSubviews"));
    if (!layout_super || !wd_adopt(app,"UIApplicationDelegate") ||
        !wd_method(app,"application:didFinishLaunchingWithOptions:",(Method)launch,"B@:@@") ||
        !wd_adopt(scene,"UIWindowSceneDelegate") || !wd_adopt(scene,"UIDocumentPickerDelegate") ||
        !wd_method(scene,"scene:willConnectToSession:options:",(Method)connect_scene,"v@:@@@") ||
        !wd_method(scene,"window",(Method)scene_window,"@@:") || !WATCH(scene,"setWindow:",change_window) ||
        !WATCH(scene,"sceneWillResignActive:",scene_event) || !WATCH(scene,"sceneDidBecomeActive:",scene_event) ||
        !WATCH(scene,"sceneDidEnterBackground:",scene_event) || !WATCH(scene,"sceneDidDisconnect:",scene_event) ||
        !WATCH(scene,"clock:",signal_event) || !WATCH(scene,"ended:",signal_event) || !WATCH(scene,"failed:",signal_event) ||
        !wd_method(scene,"documentPicker:didPickDocumentsAtURLs:",(Method)mobile_picked,"v@:@@") ||
        !wd_method(controller,"viewDidLayoutSubviews",(Method)layout,"v@:") || !mobile_editor_class(scene)) return false;
    oc.register_class(controller);
    oc.register_class(app);
    oc.register_class(scene);
    return true;
}

int main(int argc,char **argv)
{
    if (!wd_apple_init()) return 1;
    Obj pool=NEW("NSAutoreleasePool");
    int rc=interfaces() ? UIApplicationMain(argc,argv,nullptr,wd_string("WallpaperDeskApplication")) : 1;
    wd_drop(pool);
    return rc;
}
