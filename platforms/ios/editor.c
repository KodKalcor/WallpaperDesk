#include "mobile.h"
#include "export.h"
#include "updates.h"
#include "update.h"
#include <stdio.h>
#include <string.h>

static Obj color(const char *selector) { return GET(CLS("UIColor"),selector); }

static Obj attach(Obj parent,Obj view)
{
    PUT(parent,"addSubview:",view);
    wd_drop(view);
    return view;
}

static void font(Obj view,int size,bool bold)
{
    const char *name=bold ? "boldSystemFontOfSize:" : "systemFontOfSize:";
    PUT(view,"setFont:",A1(Obj,CLS("UIFont"),name,double,size));
    A1(void,view,"setMinimumScaleFactor:",double,0.72);
    FLAG(view,"setAdjustsFontSizeToFitWidth:",true);
}

static Obj label(Obj parent,const char *text,int size,bool bold)
{
    Obj view=attach(parent,NEW("UILabel"));
    font(view,size,bold);
    PUT(view,"setText:",wd_string(text));
    if (!bold) PUT(view,"setTextColor:",color("secondaryLabelColor"));
    return view;
}

static void rounded(Obj view,double radius)
{
    FLAG(view,"setClipsToBounds:",true);
    A1(void,GET(view,"layer"),"setCornerRadius:",double,radius);
}

static void bind(Obj view,int action,bool changing)
{
    ui.controls[action]=view;
    A1(void,view,"setTag:",long,action);
    A3(void,view,"addTarget:action:forControlEvents:",Obj,ui.delegate,Sel,SEL("command:"),
       unsigned long,changing ? 1UL<<12 : 1UL<<6);
}

static void button(Obj parent,int action,const char *title)
{
    Obj view=A1(Obj,CLS("UIButton"),"buttonWithType:",long,1);
    PUT(parent,"addSubview:",view);
    A2(void,view,"setTitle:forState:",Obj,wd_string(title),unsigned long,0);
    font(GET(view,"titleLabel"),15,action==APPLY);
    if (action==APPLY || action==EXPAND) {
        PUT(view,"setBackgroundColor:",color("systemBlueColor"));
        PUT(view,"setTintColor:",color("whiteColor"));
        rounded(view,11);
    } else if (action==REMOVE) PUT(view,"setTintColor:",color("systemRedColor"));
    bind(view,action,false);
}

static Obj segments(const char *const *items,int count)
{
    Obj strings=GET(CLS("NSMutableArray"),"array");
    for (int i=0;i<count;i++) PUT(strings,"addObject:",wd_string(items[i]));
    Obj view=A1(Obj,GET(CLS("UISegmentedControl"),"alloc"),"initWithItems:",Obj,strings);
    return attach(ui.scroll,view);
}

static Obj field(const char *title)
{
    Obj view=attach(ui.scroll,NEW("UITextField"));
    A1(void,view,"setBorderStyle:",long,3);
    A1(void,view,"setKeyboardType:",long,1);
    A1(void,view,"setReturnKeyType:",long,9);
    A1(void,view,"setTextAlignment:",long,1);
    PUT(view,"setAccessibilityLabel:",wd_string(title));
    PUT(view,"setPlaceholder:",wd_string(title));
    PUT(view,"setDelegate:",ui.delegate);
    return view;
}

void mobile_message(const char *text)
{
    PUT(ui.status,"setText:",wd_string(text));
}

static void level(void)
{
    char text[64];
    snprintf(text,sizeof(text),"Звук   %d %%",ui.draft.volume);
    PUT(ui.level,"setText:",wd_string(text));
}

static const int delays[]={5,WD_UNLOAD_DEFAULT,120,0};
static const int fades[]={0,1000,2000,3000,5000,10000};
enum { FADE_COUNT=sizeof(fades)/sizeof(*fades) };
enum { DELAY_COUNT=sizeof(delays)/sizeof(*delays) };

static void display_update(const WdUpdateView *view,const char *path)
{
    if (!ui.connected || !ui.active) return;
    A2(void,ui.controls[UPDATES],"setTitle:forState:",Obj,
        wd_string(view->available ? "Есть обновление" : "Обновления"),unsigned long,0);
    if (ui.information!=UPDATES) return;
    A1(void,ui.controls[UPDATE_MODE],"setSelectedSegmentIndex:",long,view->mode);
    FLAG(ui.controls[UPDATE_MODE],"setEnabled:",!view->busy && !view->confirming);
    PUT(ui.policy,"setText:",wd_string(view->description));
    PUT(ui.result,"setText:",wd_string(view->status));
    A2(void,ui.controls[UPDATE_GO],"setTitle:forState:",Obj,wd_string(view->action),unsigned long,0);
    A2(void,ui.controls[UPDATE_YES],"setTitle:forState:",Obj,wd_string(view->accept),unsigned long,0);
    FLAG(ui.controls[UPDATE_GO],"setEnabled:",!view->confirming);
    FLAG(ui.controls[UPDATE_LATER],"setHidden:",!view->available || view->confirming);
    FLAG(ui.controls[UPDATE_YES],"setHidden:",!view->confirming);
    FLAG(ui.controls[UPDATE_NO],"setHidden:",!view->confirming);
    if (path && !ui.expanded && !GET(ui.controller,"presentedViewController")) {
        Obj urls=A1(Obj,CLS("NSArray"),"arrayWithObject:",Obj,wd_file_url(path));
        Obj picker=A2(Obj,GET(CLS("UIDocumentPickerViewController"),"alloc"),
                      "initForExportingURLs:asCopy:",Obj,urls,bool,true);
        if (!picker) { mobile_message("Не удалось открыть «Файлы»."); return; }
        A3(void,ui.controller,"presentViewController:animated:completion:",Obj,picker,bool,true,Obj,nullptr);
        wd_drop(picker);
    }
}

void mobile_updates_active(void)
{
    wd_updates_active(ui.connected && ui.active,display_update);
}

void mobile_editor(void)
{
    PUT(ui.root,"setBackgroundColor:",color("systemBackgroundColor"));
    ui.title=label(ui.root,"WallpaperDesk",25,true);
    button(ui.root,EXAMPLES,"Примеры");
    ui.preview=attach(ui.root,NEW("UIView"));
    PUT(ui.preview,"setBackgroundColor:",color("blackColor"));
    rounded(ui.preview,16);
    ui.status=label(ui.root,"Подготовка…",14,false);
    button(ui.root,PREVIOUS,"Назад");
    button(ui.root,PAUSE,"Пауза");
    button(ui.root,NEXT,"Далее");
    button(ui.root,EXPAND,"Развернуть");
    ui.scroll=attach(ui.root,NEW("UIScrollView"));
    PUT(ui.scroll,"setBackgroundColor:",color("systemBackgroundColor"));
    A1(void,ui.scroll,"setKeyboardDismissMode:",long,1);
    A1(void,ui.scroll,"setContentInsetAdjustmentBehavior:",long,2);
    ui.header=label(ui.scroll,"Плейлист",20,true);
    button(ui.scroll,NEW_LIST,"Очистить");
    button(ui.scroll,ADD,"Добавить");
    button(ui.scroll,OPEN,"Открыть");
    button(ui.scroll,EXPORT,"Экспорт");
    const char *modes[]={"Цикл","Микс","Раз","Часы","Тема"};
    bind(segments(modes,5),ORDER,true);
    ui.list=attach(ui.scroll,NEW("UITableView"));
    A1(void,ui.list,"setRowHeight:",double,56);
    PUT(ui.list,"setBackgroundColor:",color("secondarySystemBackgroundColor"));
    PUT(ui.list,"setDelegate:",ui.delegate);
    PUT(ui.list,"setDataSource:",ui.delegate);
    rounded(ui.list,12);
    button(ui.scroll,UP,"Выше");
    button(ui.scroll,DOWN,"Ниже");
    button(ui.scroll,REPEAT,"Повтор");
    button(ui.scroll,REMOVE,"Удалить");
    ui.caption=label(ui.scroll,"Секунды (0 — авто)                   Время (ЧЧ:ММ)",13,false);
    ui.seconds=field("Секунды");
    ui.time=field("Время");
    const char *fits[]={"Заполнить","Целиком","Растянуть","Центр"};
    ui.fit=segments(fits,4);
    button(ui.scroll,UPSCALE,"Апскейл видео");
    const char *sizes[]={"2×","HD","FHD","QHD","4K","Авто"};
    const char *details[]={"Мягко","Баланс","Чётко"};
    bind(segments(sizes,WD_EXPORT_CHOICES),SCALE_TARGET,true);
    bind(segments(details,3),SCALE_DETAIL,true);
    A1(void,ui.controls[SCALE_TARGET],"setSelectedSegmentIndex:",long,WD_EXPORT_SCREEN);
    A1(void,ui.controls[SCALE_DETAIL],"setSelectedSegmentIndex:",long,1);
    PUT(ui.controls[SCALE_TARGET],"setAccessibilityLabel:",wd_string("Разрешение копии. Авто учитывает размер экрана."));
    PUT(ui.controls[SCALE_DETAIL],"setAccessibilityLabel:",wd_string("Резкость"));
    button(ui.scroll,SCALE_COMPARE,"Сравнить кадр");
    const char *moments[]={"15 %","50 %","85 %"};
    bind(segments(moments,3),SCALE_SAMPLE,true);
    A1(void,ui.controls[SCALE_SAMPLE],"setSelectedSegmentIndex:",long,1);
    PUT(ui.controls[SCALE_SAMPLE],"setAccessibilityLabel:",wd_string("Момент в видео"));
    ui.proof_title=label(ui.scroll,"До фильтра               После фильтра",14,true);
    A1(void,ui.proof_title,"setTextAlignment:",long,1);
    ui.proof=attach(ui.scroll,NEW("UIView"));
    rounded(ui.proof,10);
    PUT(ui.proof,"setBackgroundColor:",color("blackColor"));
    Obj split=attach(ui.scroll,NEW("UISlider"));
    PUT(split,"setAccessibilityLabel:",wd_string("Граница до и после обработки"));
    A1(void,split,"setValue:",float,0.5f);
    bind(split,SCALE_SPLIT,true);
    button(ui.scroll,SCALE_ZOOM,"1:1");
    ui.scale_hint=label(ui.scroll,"",14,false);
    A1(void,ui.scale_hint,"setNumberOfLines:",long,3);
    button(ui.scroll,SCALE_START,"Создать копию");
    button(ui.scroll,SCALE_USE,"Использовать в шаге");
    ui.level=label(ui.scroll,"",15,true);
    Obj slider=attach(ui.scroll,NEW("UISlider"));
    PUT(slider,"setAccessibilityLabel:",wd_string("Громкость"));
    A1(void,slider,"setMaximumValue:",float,100.0f);
    A1(void,slider,"setValue:",float,(float)ui.draft.volume);
    bind(slider,VOLUME,true);
    level();
    ui.unload=label(ui.scroll,"Выгрузка при потере активности",15,true);
    const char *names[]={"5 с","30 с","2 мин","Никогда"};
    static_assert(DELAY_COUNT==sizeof(names)/sizeof(*names));
    Obj delay=segments(names,DELAY_COUNT);
    bind(delay,UNLOAD_AFTER,true);
    PUT(delay,"setAccessibilityLabel:",wd_string("Выгрузка при потере активности"));
    Obj saved=A1(Obj,GET(CLS("NSUserDefaults"),"standardUserDefaults"),"objectForKey:",Obj,wd_string("unloadSeconds"));
    long wanted=saved ? A0(long,saved,"integerValue") : WD_UNLOAD_DEFAULT;
    long position=1;
    for (int i=0;i<DELAY_COUNT;i++) if (delays[i]==wanted) position=i;
    ui.draft.unload_seconds=delays[position];
    A1(void,delay,"setSelectedSegmentIndex:",long,position);
    ui.fade=label(ui.scroll,"Переход видео и звука",15,true);
    const char *fade_names[]={"Нет","1 с","2 с","3 с","5 с","10 с"};
    static_assert(FADE_COUNT==sizeof(fade_names)/sizeof(*fade_names));
    Obj duration=segments(fade_names,FADE_COUNT);
    bind(duration,FADE,true);
    PUT(duration,"setAccessibilityLabel:",wd_string("Плавный переход между сценами"));
    Obj prefs=GET(CLS("NSUserDefaults"),"standardUserDefaults");
    saved=A1(Obj,prefs,"objectForKey:",Obj,wd_string("fadeMs"));
    wanted=saved ? A0(long,saved,"integerValue") : WD_FADE_DEFAULT;
    position=4;
    for (int i=0;i<FADE_COUNT;i++) if (fades[i]==wanted) position=i;
    ui.draft.fade_ms=fades[position];
    A1(void,duration,"setSelectedSegmentIndex:",long,position);
    ui.sync=label(ui.scroll,"Учитывать время, пока просмотр скрыт",14,false);
    A1(void,ui.sync,"setNumberOfLines:",long,2);
    Obj sync=attach(ui.scroll,NEW("UISwitch"));
    ui.draft.sync_hidden=!A1(bool,prefs,"boolForKey:",Obj,wd_string("freezeHidden"));
    FLAG(sync,"setOn:",ui.draft.sync_hidden);
    PUT(sync,"setAccessibilityLabel:",wd_string("Учитывать время, пока просмотр скрыт"));
    bind(sync,SYNC_HIDDEN,true);
    button(ui.scroll,APPLY,"Применить");
    button(ui.scroll,SHARE,"Сохранить кадр");
    ui.hint=label(ui.scroll,"Выберите «Сохранить изображение». Установить его можно в настройках обоев.",14,false);
    A1(void,ui.hint,"setNumberOfLines:",long,3);
    ui.credit=label(ui.scroll,"Разработчик — KodKalcor\nИздатель — VARNETH INTERACTIVE",13,false);
    A1(void,ui.credit,"setNumberOfLines:",long,2);
    button(ui.scroll,ABOUT,"О программе");
    button(ui.scroll,UPDATES,"Обновления");
    ui.version=label(ui.scroll,"WallpaperDesk " WD_VERSION "   ·   iOS и iPadOS",17,true);
    ui.about=label(ui.scroll,"Плейлисты с фото и видео. Сохраните кадр для установки в настройках обоев.\n\n"
                   "© 2026 KodKalcor   ·   Лицензия MIT",14,false);
    A1(void,ui.about,"setNumberOfLines:",long,0);
    button(ui.scroll,AUTHOR,"Разработчик · KodKalcor");
    button(ui.scroll,PUBLISHER,"Издатель · VARNETH INTERACTIVE");
    button(ui.scroll,CODE,"Исходный код и лицензия");
    button(ui.scroll,RELEASES,"История версий на GitHub");
    const char *update_modes[]={"Спросить","Авто","Вручную"};
    static_assert(sizeof(update_modes)/sizeof(*update_modes)==WD_UPDATE_COUNT);
    bind(segments(update_modes,WD_UPDATE_COUNT),UPDATE_MODE,true);
    PUT(ui.controls[UPDATE_MODE],"setAccessibilityLabel:",wd_string("Проверка обновлений"));
    ui.policy=label(ui.scroll,"",14,false);
    ui.result=label(ui.scroll,"",14,false);
    A1(void,ui.policy,"setNumberOfLines:",long,0);
    A1(void,ui.result,"setNumberOfLines:",long,0);
    button(ui.scroll,UPDATE_GO,"Проверить сейчас");
    button(ui.scroll,UPDATE_LATER,"Позже");
    button(ui.scroll,UPDATE_YES,"Подтвердить");
    button(ui.scroll,UPDATE_NO,"Отмена");
}

static void frame(Obj view,double x,double y,double w,double h)
{
    Box rect=box(x,y,w,h);
    Box old=wd_box(view,"frame");
    if (memcmp(&rect,&old,sizeof(rect))) A1(void,view,"setFrame:",Box,rect);
}

static void row(int start,unsigned n,double x,double y,double width)
{
    double cell=(width-(n-1)*6)/n;
    for (unsigned i=0;i<n;i++) frame(ui.controls[start+i],x+i*(cell+6),y,cell,44);
}

void mobile_size(void)
{
    Box safe=wd_box(GET(ui.root,"safeAreaLayoutGuide"),"layoutFrame");
    if (safe.size.w<180 || safe.size.h<200) return;
    bool wide=safe.size.w>=630 && safe.size.w>safe.size.h;
    double width=safe.size.w-32;
    if (width>1180) width=1180;
    double x=safe.origin.x+(safe.size.w-width)/2,y=safe.origin.y,h=safe.size.h;
    double w=wide ? (width-22)*0.46 : width;
    double content=wide ? width-w-22 : width;
    double height=wide ? h-140 : h*0.265;
    if (!wide && height>335) height=335;
    if (height<72) height=72;
    bool full=ui.expanded;
    FLAG(ui.title,"setHidden:",full);
    FLAG(ui.scroll,"setHidden:",full);
    FLAG(ui.controls[EXAMPLES],"setHidden:",full);
    FLAG(ui.status,"setHidden:",full);
    for (int i=PREVIOUS;i<=NEXT;i++) FLAG(ui.controls[i],"setHidden:",full);
    rounded(ui.preview,full ? 0 : 16);
    if (full) {
        Box canvas=wd_box(ui.root,"bounds");
        frame(ui.preview,0,0,canvas.size.w,canvas.size.h);
        frame(ui.controls[EXPAND],x+width-104,y+8,104,44);
    } else {
        frame(ui.title,x,y,w-96,50);
        frame(ui.controls[EXAMPLES],x+w-90,y+3,90,44);
        frame(ui.preview,x,y+54,w,height);
        frame(ui.status,x,y+height+54,w,28);
        row(PREVIOUS,4,x,y+height+82,w);
        double top=(wide || ui.typing) ? 0 : height+134;
        frame(ui.scroll,wide ? x+w+22 : x,y+top,content,h>top ? h-top : 1);
    }
    Box canvas=wd_box(ui.preview,"bounds");
    double scale=A0(double,ui.preview,"contentScaleFactor");
    stage_size(&stage,canvas.size.w,canvas.size.h,scale);
    if (full) return;
    frame(ui.header,0,4,content-98,44);
    frame(ui.controls[NEW_LIST],content-92,4,92,44);
    row(ADD,3,0,48,content);
    frame(ui.controls[ORDER],0,98,content,36);
    frame(ui.list,0,148,content,198);
    row(UP,4,0,350,content);
    frame(ui.caption,0,401,content,23);
    frame(ui.seconds,0,426,content/2-5,42);
    frame(ui.time,content/2+5,426,content/2-5,42);
    frame(ui.fit,0,482,content,36);
    frame(ui.controls[UPSCALE],0,524,content,44);
    bool comparing=ui.scale_open && ui.compare_open;
    for (int i=SCALE_TARGET;i<=SCALE_USE;i++) {
        bool detail=i>=SCALE_SAMPLE && i<=SCALE_ZOOM;
        FLAG(ui.controls[i],"setHidden:",detail ? !comparing : !ui.scale_open);
    }
    FLAG(ui.proof,"setHidden:",!comparing);
    FLAG(ui.proof_title,"setHidden:",!comparing);
    FLAG(ui.scale_hint,"setHidden:",!ui.scale_open);
    double extra=48;
    if (ui.scale_open) {
        frame(ui.controls[SCALE_TARGET],0,575,content,36);
        frame(ui.controls[SCALE_DETAIL],0,618,content,36);
        frame(ui.controls[SCALE_COMPARE],0,660,content,44);
        double at=706;
        if (comparing) {
            double pixels=content*9/16;
            if (pixels>330) pixels=330;
            if (pixels<128) pixels=128;
            frame(ui.controls[SCALE_SAMPLE],0,at,content,36);
            frame(ui.proof_title,0,at+40,content,26);
            frame(ui.proof,0,at+68,content,pixels);
            frame(ui.controls[SCALE_SPLIT],3,at+72+pixels,content-96,44);
            frame(ui.controls[SCALE_ZOOM],content-88,at+72+pixels,88,44);
            at+=120+pixels;
            mobile_scale_layout();
        }
        frame(ui.scale_hint,0,at,content,60);
        frame(ui.controls[SCALE_START],0,at+62,content,44);
        frame(ui.controls[SCALE_USE],0,at+108,content,44);
        extra=at-370;
    }
    frame(ui.level,0,532+extra,108,48);
    frame(ui.controls[VOLUME],112,532+extra,content-116,48);
    frame(ui.unload,0,588+extra,content,26);
    frame(ui.controls[UNLOAD_AFTER],0,620+extra,content,36);
    frame(ui.fade,0,672+extra,content,26);
    frame(ui.controls[FADE],0,704+extra,content,36);
    frame(ui.sync,0,752+extra,content-68,44);
    frame(ui.controls[SYNC_HIDDEN],content-55,758+extra,51,31);
    row(APPLY,2,0,808+extra,content);
    frame(ui.hint,0,862+extra,content,58);
    frame(ui.credit,0,928+extra,content,48);
    row(ABOUT,2,0,981+extra,content);
    bool about=ui.information==ABOUT,updates=ui.information==UPDATES;
    FLAG(ui.version,"setHidden:",!about && !updates);
    frame(ui.version,0,1038+extra,content,32);
    FLAG(ui.about,"setHidden:",!about);
    frame(ui.about,0,1078+extra,content,108);
    for (int i=AUTHOR;i<=CODE;i++) {
        FLAG(ui.controls[i],"setHidden:",!about);
        frame(ui.controls[i],0,1192+extra+(i-AUTHOR)*48,content,44);
    }
    FLAG(ui.policy,"setHidden:",!updates);
    FLAG(ui.result,"setHidden:",!updates);
    FLAG(ui.controls[RELEASES],"setHidden:",!about && !updates);
    for (int i=UPDATE_MODE;i<COUNT;i++) {
        if (!updates || i==UPDATE_MODE || i==UPDATE_GO) FLAG(ui.controls[i],"setHidden:",!updates);
    }
    frame(ui.controls[UPDATE_MODE],0,1082+extra,content,36);
    frame(ui.policy,0,1124+extra,content,74);
    frame(ui.result,0,1203+extra,content,126);
    row(UPDATE_YES,2,0,1334+extra,content);
    frame(ui.controls[UPDATE_GO],0,1385+extra,content-74,44);
    frame(ui.controls[UPDATE_LATER],content-72,1385+extra,72,44);
    frame(ui.controls[RELEASES],0,updates ? 1437+extra : 1336+extra,content,44);
    Extent size={content,updates ? 1506+extra : about ? 1408+extra : ui.typing ? 1356+extra : 1052+extra};
    A1(void,ui.scroll,"setContentSize:",Extent,size);
}

static bool commit_step(void)
{
    if (!ui.draft.plan.deck.count) return true;
    const char *seconds=A0(const char *,GET(ui.seconds,"text"),"UTF8String");
    const char *time=A0(const char *,GET(ui.time,"text"),"UTF8String");
    int fit=(int)A0(long,ui.fit,"selectedSegmentIndex");
    bool valid=seconds && time && album_edit(&ui.draft,ui.row,seconds,time,fit);
    if (!valid) mobile_message("Укажите 0–86400 секунд и время в формате ЧЧ:ММ.");
    return valid;
}

static Obj path_at(unsigned index)
{
    return A2(Obj,CLS("NSIndexPath"),"indexPathForRow:inSection:",long,index,long,0);
}

static long selected_order(const WdPlan *plan)
{
    return plan->trigger==WD_ON_SIGNIN ? -1 : wd_plan_preset(plan);
}

void mobile_refresh(unsigned index)
{
    WdPlan *plan=&ui.draft.plan;
    unsigned n=plan->deck.count;
    ui.row=index<n ? index : n ? n-1 : 0;
    char title[80];
    snprintf(title,sizeof(title),"Плейлист   ·   %u%s",n,plan->trigger==WD_ON_SIGNIN ? "   ·   Вход в Windows" : "");
    PUT(ui.header,"setText:",wd_string(title));
    A1(void,ui.controls[ORDER],"setSelectedSegmentIndex:",long,selected_order(plan));
    ACTION(ui.list,"reloadData");
    FLAG(ui.controls[UP],"setEnabled:",ui.row>0);
    FLAG(ui.controls[DOWN],"setEnabled:",ui.row+1<n);
    FLAG(ui.controls[REPEAT],"setEnabled:",n && n<WD_STEPS);
    FLAG(ui.controls[REMOVE],"setEnabled:",n>0);
    FLAG(ui.controls[NEW_LIST],"setEnabled:",n>0);
    FLAG(ui.controls[EXPORT],"setEnabled:",n>0);
    FLAG(ui.controls[APPLY],"setEnabled:",n>0);
    FLAG(ui.fit,"setEnabled:",n>0);
    FLAG(ui.seconds,"setEnabled:",n>0 && plan->trigger!=WD_ON_THEME && plan->mode!=WD_DAILY);
    FLAG(ui.time,"setEnabled:",n>0 && plan->trigger!=WD_ON_THEME);
    char seconds[12]="",time[12]="";
    WdFit fit=WD_COVER;
    if (n) {
        const WdStep *step=&plan->deck.steps[ui.row];
        snprintf(seconds,sizeof(seconds),"%u",step->seconds);
        snprintf(time,sizeof(time),"%02u:%02u",step->minute/60,step->minute%60);
        fit=step->fit;
        A3(void,ui.list,"selectRowAtIndexPath:animated:scrollPosition:",Obj,path_at(ui.row),bool,false,long,0);
        A3(void,ui.list,"scrollToRowAtIndexPath:atScrollPosition:animated:",Obj,path_at(ui.row),long,0,bool,false);
    }
    PUT(ui.seconds,"setText:",wd_string(seconds));
    PUT(ui.time,"setText:",wd_string(time));
    A1(void,ui.fit,"setSelectedSegmentIndex:",long,fit);
    mobile_scale_update();
}

static long rows(Obj self,Sel cmd,Obj list,long section)
{
    (void)self; (void)cmd; (void)list; (void)section;
    return ui.draft.plan.deck.count;
}

static Obj cell(Obj self,Sel cmd,Obj list,Obj path)
{
    (void)self; (void)cmd;
    Obj key=wd_string("step");
    Obj item=A1(Obj,list,"dequeueReusableCellWithIdentifier:",Obj,key);
    if (!item) {
        item=A2(Obj,GET(CLS("UITableViewCell"),"alloc"),"initWithStyle:reuseIdentifier:",long,3,Obj,key);
        ACTION(item,"autorelease");
        PUT(item,"setBackgroundColor:",color("secondarySystemBackgroundColor"));
    }
    unsigned i=(unsigned)A0(long,path,"row");
    if (i>=ui.draft.plan.deck.count) return item;
    const WdStep *step=&ui.draft.plan.deck.steps[i];
    const char *name=ui.draft.plan.paths[i],*slash=strrchr(name,'/');
    const char *fits[]={"заполнить","целиком","растянуть","центр"};
    char subtitle[168],length[40];
    if (ui.draft.plan.mode==WD_DAILY)
        snprintf(length,sizeof(length),"%02u:%02u",step->minute/60,step->minute%60);
    else if (ui.draft.plan.trigger==WD_ON_THEME)
        snprintf(length,sizeof(length),"%s",i==0 ? "светлая тема" : i==1 ? "тёмная тема" : "вручную");
    else if (step->seconds) snprintf(length,sizeof(length),"%u с",step->seconds);
    else snprintf(length,sizeof(length),"%s",ui.draft.video[i] ? "до конца" : "60 с");
    snprintf(subtitle,sizeof(subtitle),"%u   ·   %s   ·   %s   ·   %s",i+1,ui.draft.video[i] ? "Видео" : "Фото",
             length,fits[step->fit]);
    PUT(GET(item,"textLabel"),"setText:",wd_string(slash ? slash+1 : name));
    PUT(GET(item,"detailTextLabel"),"setText:",wd_string(subtitle));
    PUT(GET(item,"detailTextLabel"),"setTextColor:",color("secondaryLabelColor"));
    return item;
}

static void select_row(Obj self,Sel cmd,Obj list,Obj path)
{
    (void)self; (void)cmd; (void)list;
    (void)A1(bool,ui.root,"endEditing:",bool,true);
    unsigned i=(unsigned)A0(long,path,"row");
    if (commit_step()) mobile_refresh(i);
    else A3(void,ui.list,"selectRowAtIndexPath:animated:scrollPosition:",Obj,path_at(ui.row),bool,false,long,0);
}

static void typing(Obj self,Sel cmd,Obj field_view)
{
    (void)self; (void)field_view;
    if (!ui.connected) return;
    ui.typing=cmd==SEL("textFieldDidBeginEditing:");
    mobile_size();
    Point offset={0,ui.typing ? 366 : 336};
    A2(void,ui.scroll,"setContentOffset:animated:",Point,offset,bool,true);
    if (!ui.typing) commit_step();
}

static bool done(Obj self,Sel cmd,Obj input)
{
    (void)self; (void)cmd;
    (void)A0(bool,input,"resignFirstResponder");
    if (commit_step()) mobile_refresh(ui.row);
    return true;
}

static void information(int action)
{
    const char *url=nullptr;
    switch (action) {
    case ABOUT: case UPDATES: {
        wd_updates_hide();
        ui.information=ui.information==action ? 0 : action;
        mobile_size();
        wd_updates_refresh();
        Box target=wd_box(ui.controls[ABOUT],"frame");
        if (ui.information) target.size.h=275;
        A2(void,ui.scroll,"scrollRectToVisible:animated:",Box,target,bool,true);
        return;
    }
    case UPDATE_MODE: wd_updates_mode(A0(long,ui.controls[UPDATE_MODE],"selectedSegmentIndex")); return;
    case UPDATE_GO: wd_updates_click(WD_NOTICE_ACTION); return;
    case UPDATE_YES: wd_updates_click(WD_NOTICE_ACCEPT); return;
    case UPDATE_NO: wd_updates_click(WD_NOTICE_CANCEL); return;
    case UPDATE_LATER: wd_updates_click(WD_NOTICE_LATER); return;
    case AUTHOR: url="https://github.com/KodKalcor"; break;
    case PUBLISHER: url="https://varneth.ru/"; break;
    case CODE: url="https://github.com/KodKalcor/WallpaperDesk/blob/main/LICENSE"; break;
    case RELEASES: url=WD_RELEASES_URL; break;
    default: return;
    }
    Obj target=A1(Obj,CLS("NSURL"),"URLWithString:",Obj,wd_string(url));
    A3(void,GET(CLS("UIApplication"),"sharedApplication"),"openURL:options:completionHandler:",
       Obj,target,Obj,GET(CLS("NSDictionary"),"dictionary"),Obj,nullptr);
}

static void command(Obj self,Sel cmd,Obj view)
{
    (void)cmd;
    int action=(int)A0(long,view,"tag");
    if (!ui.connected || self!=ui.delegate || (unsigned)action>=COUNT) return;
    if (action>=ABOUT) {
        (void)A1(bool,ui.root,"endEditing:",bool,true);
        information(action);
        return;
    }
    if (action>=UPSCALE && action<SCALE_START) {
        if (action!=SCALE_SPLIT) (void)A1(bool,ui.root,"endEditing:",bool,true);
        mobile_scale(action);
        return;
    }
    if (action==SCALE_START && mobile_scale_stop(false)) return;
    if (action==FADE || action==SYNC_HIDDEN) {
        long index=A0(long,ui.controls[FADE],"selectedSegmentIndex");
        if (index<0 || index>=FADE_COUNT) return;
        ui.draft.fade_ms=fades[index];
        ui.draft.sync_hidden=A0(bool,ui.controls[SYNC_HIDDEN],"isOn");
        stage_timing(&stage,ui.draft.fade_ms,ui.draft.sync_hidden);
        Obj prefs=GET(CLS("NSUserDefaults"),"standardUserDefaults");
        A2(void,prefs,"setInteger:forKey:",long,ui.draft.fade_ms,Obj,wd_string("fadeMs"));
        A2(void,prefs,"setBool:forKey:",bool,!ui.draft.sync_hidden,Obj,wd_string("freezeHidden"));
        return;
    }
    if (action==UNLOAD_AFTER) {
        long position=A0(long,view,"selectedSegmentIndex");
        if (position<0 || position>=DELAY_COUNT) return;
        ui.draft.unload_seconds=delays[position];
        stage_unload_after(&stage,ui.draft.unload_seconds);
        A2(void,GET(CLS("NSUserDefaults"),"standardUserDefaults"),"setInteger:forKey:",
           long,ui.draft.unload_seconds,Obj,wd_string("unloadSeconds"));
        return;
    }
    if (action==VOLUME) {
        ui.draft.volume=(int)(A0(float,view,"value")+0.5f);
        stage_volume(&stage,ui.draft.volume);
        level();
        A2(void,GET(CLS("NSUserDefaults"),"standardUserDefaults"),"setInteger:forKey:",long,ui.draft.volume,
           Obj,wd_string("volume"));
        return;
    }
    (void)A1(bool,ui.root,"endEditing:",bool,true);
    switch (action) {
    case PREVIOUS: case NEXT:
        if (ui.paused) mobile_message("Нажмите «Пуск» для продолжения.");
        else stage_move(&stage,action==NEXT ? 1 : -1);
        return;
    case PAUSE:
        ui.paused=!ui.paused;
        mobile_activity();
        A2(void,view,"setTitle:forState:",Obj,wd_string(ui.paused ? "Пуск" : "Пауза"),unsigned long,0);
        return;
    case EXPAND:
        wd_updates_hide();
        ui.expanded=!ui.expanded;
        A2(void,view,"setTitle:forState:",Obj,wd_string(ui.expanded ? "Свернуть" : "Развернуть"),unsigned long,0);
        mobile_size();
        return;
    case SHARE: mobile_share(true); return;
    default: break;
    }
    if (ui.busy) {
        A1(void,ui.controls[ORDER],"setSelectedSegmentIndex:",long,selected_order(&ui.draft.plan));
        mobile_message("Дождитесь окончания обработки.");
        return;
    }
    if (action==OPEN) { mobile_choose(true); return; }
    if (action==NEW_LIST) {
        wd_plan_release(&ui.draft.plan);
        memset(ui.draft.video,0,sizeof(ui.draft.video));
        mobile_refresh(0);
        mobile_message("Добавьте фото или видео. Исходные файлы сохранены.");
        return;
    }
    if (action==EXAMPLES) {
        if (album_open(&ui.draft,path_of(child_path(ui.examples,"Tour.wdlist")))) {
            mobile_refresh(0);
            mobile_run(false);
        } else mobile_message("Файлы примеров недоступны.");
        return;
    }
    if (action!=REMOVE && !commit_step()) {
        A1(void,ui.controls[ORDER],"setSelectedSegmentIndex:",long,selected_order(&ui.draft.plan));
        return;
    }
    unsigned i=ui.row;
    switch (action) {
    case ADD: mobile_choose(false); return;
    case SCALE_START: case SCALE_USE: mobile_scale(action); return;
    case EXPORT: mobile_share(false); return;
    case ORDER: album_order(&ui.draft,(int)A0(long,view,"selectedSegmentIndex")); break;
    case UP: if (album_move(&ui.draft,i,-1)) i--; break;
    case DOWN: if (album_move(&ui.draft,i,1)) i++; break;
    case REPEAT: if (album_repeat(&ui.draft,i)) i++; break;
    case REMOVE: album_remove(&ui.draft,i); break;
    case APPLY: mobile_run(true); break;
    default: return;
    }
    mobile_refresh(i);
}

bool mobile_editor_class(Obj owner)
{
    return wd_adopt(owner,"UITableViewDataSource") && wd_adopt(owner,"UITableViewDelegate") &&
        wd_adopt(owner,"UITextFieldDelegate") && WATCH(owner,"command:",command) &&
        wd_method(owner,"tableView:numberOfRowsInSection:",(Method)rows,"q@:@q") &&
        wd_method(owner,"tableView:cellForRowAtIndexPath:",(Method)cell,"@@:@@") &&
        wd_method(owner,"tableView:didSelectRowAtIndexPath:",(Method)select_row,"v@:@@") &&
        WATCH(owner,"textFieldDidBeginEditing:",typing) && WATCH(owner,"textFieldDidEndEditing:",typing) &&
        wd_method(owner,"textFieldShouldReturn:",(Method)done,"B@:@");
}
