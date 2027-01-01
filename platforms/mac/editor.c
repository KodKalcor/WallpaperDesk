#include "desk.h"
#include "sheet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const modes[]={"По кругу","Перемешать","Один проход","По часам","По теме","Вход в Windows"};
static const char *const fits[]={"Заполнить","Вписать","Растянуть","По центру"};

static const int delays[]={1,5,15,30,60,120,300,600,1800,3600,0};
static const int fades[]={0,500,1000,2000,3000,5000,8000,10000};
static const char *const fade_names[]={"Выкл.","0,5 с","1 с","2 с","3 с","5 с","8 с","10 с"};
enum { FADE_COUNT=sizeof(fades)/sizeof(*fades) };
static_assert(FADE_COUNT==sizeof(fade_names)/sizeof(*fade_names));
static const char *const delay_labels[]={"1 с","5 с","15 с","30 с","1 мин","2 мин","5 мин","10 мин","30 мин","1 ч","Никогда"};
enum { DELAY_COUNT=sizeof(delays)/sizeof(*delays) };
static_assert(DELAY_COUNT==sizeof(delay_labels)/sizeof(*delay_labels));

static struct {
    WdExport work;
    WdExportResult result;
    dispatch_group_t group;
    char *source;
    int step;
} export_job;

static Obj view(Obj item,Box position)
{
    A1(void,item,"setFrame:",Box,position);
    PUT(GET(mac.window,"contentView"),"addSubview:",item);
    return item;
}

static Obj label(const char *text,Box position,double size,bool bold)
{
    Obj item=A1(Obj,CLS("NSTextField"),"labelWithString:",Obj,wd_string(text));
    Obj font=A1(Obj,CLS("NSFont"),bold ? "boldSystemFontOfSize:" : "systemFontOfSize:",double,size);
    PUT(item,"setFont:",font);
    A1(void,item,"setLineBreakMode:",long,4);
    if (!bold && size<=12) PUT(item,"setTextColor:",GET(CLS("NSColor"),"secondaryLabelColor"));
    return view(item,position);
}

static Obj button(const char *title,int command,Box rect)
{
    Obj b=A3(Obj,CLS("NSButton"),"buttonWithTitle:target:action:",Obj,wd_string(title),
             Obj,mac.delegate,Sel,SEL("command:"));
    A1(void,b,"setTag:",long,command);
    return view(b,rect);
}

static void bind(Obj item,long code)
{
    PUT(item,"setTarget:",mac.delegate);
    A1(void,item,"setAction:",Sel,SEL("command:"));
    A1(void,item,"setTag:",long,code);
}

static Obj choice(Box rect,const char *const *labels,int count,int command)
{
    Obj item=A2(Obj,GET(CLS("NSPopUpButton"),"alloc"),"initWithFrame:pullsDown:",Box,rect,bool,false);
    for (int i=0;i<count;i++) PUT(item,"addItemWithTitle:",wd_string(labels[i]));
    if (command) bind(item,command);
    view(item,rect);
    wd_drop(item);
    return item;
}

static Obj field(Box rect,const char *value,const char *hint)
{
    Obj item=A1(Obj,CLS("NSTextField"),"textFieldWithString:",Obj,wd_string(value));
    PUT(item,"setPlaceholderString:",wd_string(hint));
    PUT(item,"setToolTip:",wd_string(hint));
    bind(item,SAVE_STEP);
    return view(item,rect);
}

static const char *text_value(Obj field)
{
    return A0(const char *,GET(field,"stringValue"),"UTF8String");
}

static void set_string(Obj field,const char *value)
{
    if (field) PUT(field,"setStringValue:",wd_string(value));
}

void mac_info(const char *text)
{
    set_string(mac.editor_status,text);
    if (mac.editor_status) PUT(mac.editor_status,"setToolTip:",wd_string(text));
}

static int selected(Obj item) { return (int)A0(long,item,"indexOfSelectedItem"); }
static void select_at(Obj item,int index) { A1(void,item,"selectItemAtIndex:",long,index); }

static void show_step(void)
{
    int i=mac.selected;
    bool valid=i>=0 && (unsigned)i<mac.draft.plan.deck.count;
    FLAG(mac.upscale,"setEnabled:",export_job.group || export_job.work.path || (valid && mac.draft.video[i]));
    WdStep step=valid ? mac.draft.plan.deck.steps[i] : (WdStep){};
    char buf[32];
    snprintf(buf,sizeof(buf),"%u",step.seconds);
    set_string(mac.seconds,buf);
    snprintf(buf,sizeof(buf),"%02u:%02u",step.minute/60,step.minute%60);
    set_string(mac.minute,buf);
    select_at(mac.fit,step.fit);
    FLAG(mac.seconds,"setEnabled:",valid && mac.draft.plan.mode!=WD_DAILY && mac.draft.plan.trigger!=WD_ON_THEME);
    FLAG(mac.minute,"setEnabled:",valid && mac.draft.plan.trigger!=WD_ON_THEME);
    FLAG(mac.fit,"setEnabled:",valid);
}

static void reload(int row)
{
    mac.syncing=true;
    unsigned count=mac.draft.plan.deck.count;
    mac.selected=!count ? -1 : row<0 ? 0 : (unsigned)row>=count ? (int)count-1 : row;
    select_at(mac.mode,wd_plan_preset(&mac.draft.plan));
    ACTION(mac.table,"reloadData");
    if (mac.selected>=0) {
        Obj set=A1(Obj,CLS("NSIndexSet"),"indexSetWithIndex:",unsigned long,mac.selected);
        A2(void,mac.table,"selectRowIndexes:byExtendingSelection:",Obj,set,bool,false);
        A1(void,mac.table,"scrollRowToVisible:",long,mac.selected);
    }
    show_step();
    mac.syncing=false;
}

static long row_count(Obj self,Sel selector,Obj table)
{
    (void)self; (void)selector; (void)table;
    return (long)mac.draft.plan.deck.count;
}

static Obj row_value(Obj self,Sel selector,Obj table,Obj column,long row)
{
    (void)self; (void)selector; (void)table;
    const WdPlan *p=&mac.draft.plan;
    if (row<0 || (unsigned long)row>=p->deck.count) return wd_string("");
    const WdStep *step=&p->deck.steps[row];
    const char *path=p->paths[row];
    char value[64];
    switch (A0(int,GET(column,"identifier"),"intValue")) {
        case 0: snprintf(value,sizeof(value),"%ld",row+1); break;
        case 1: {
            const char *base=strrchr(path,'/');
            return wd_string(base ? base+1 : path);
        }
        case 2:
            if (p->mode==WD_DAILY) snprintf(value,sizeof(value),"%02u:%02u",step->minute/60,step->minute%60);
            else if (p->trigger==WD_ON_THEME) return wd_string(row==0 ? "Светлая" : row==1 ? "Тёмная" : "Вручную");
            else if (step->seconds) snprintf(value,sizeof(value),"%u с",step->seconds);
            else return wd_string(mac.draft.video[row] ? "До конца" : "60 с");
            break;
        case 3: return wd_string(fits[step->fit]);
        default: return wd_string("");
    }
    return wd_string(value);
}

static bool commit_step(void)
{
    if (mac.syncing || mac.selected<0) return true;
    if (!album_edit(&mac.draft,(unsigned)mac.selected,text_value(mac.seconds),
                    text_value(mac.minute),selected(mac.fit))) {
        mac_info("Проверьте длительность от 0 до 86 400 и время в формате ЧЧ:ММ");
        return false;
    }
    return true;
}

static void changed(Obj self,Sel selector,Obj notification)
{
    (void)self; (void)selector; (void)notification;
    if (mac.syncing) return;
    int target=(int)A0(long,mac.table,"selectedRow");
    if (target==mac.selected) return;
    if (!commit_step()) {
        if (mac.selected>=0) {
            mac.syncing=true;
            Obj set=A1(Obj,CLS("NSIndexSet"),"indexSetWithIndex:",unsigned long,mac.selected);
            A2(void,mac.table,"selectRowIndexes:byExtendingSelection:",Obj,set,bool,false);
            mac.syncing=false;
        }
        return;
    }
    reload(target);
}

bool mac_editor_class(Obj cls)
{
    return wd_method(cls,"numberOfRowsInTableView:",(Method)row_count,"q@:@") &&
           wd_method(cls,"tableView:objectValueForTableColumn:row:",(Method)row_value,"@@:@@q") &&
           WATCH(cls,"tableViewSelectionDidChange:",changed);
}

static void make_table(void)
{
    Box rect=box(24,222,532,268);
    Obj scroll=A1(Obj,GET(CLS("NSScrollView"),"alloc"),"initWithFrame:",Box,rect);
    FLAG(scroll,"setHasVerticalScroller:",true);
    FLAG(scroll,"setAutohidesScrollers:",true);
    A1(void,scroll,"setBorderType:",unsigned long,2);
    Obj table=A1(Obj,GET(CLS("NSTableView"),"alloc"),"initWithFrame:",Box,box(0,0,510,260));
    mac.table=table;
    A1(void,table,"setRowHeight:",double,30);
    FLAG(table,"setUsesAlternatingRowBackgroundColors:",true);
    FLAG(table,"setAllowsMultipleSelection:",false);
    static const char *const titles[]={"№","Файл","Показ","Масштаб"};
    static const double widths[]={36,252,89,106};
    for (int i=0;i<4;i++) {
        char number[2]={(char)('0'+i),0};
        Obj column=A1(Obj,GET(CLS("NSTableColumn"),"alloc"),"initWithIdentifier:",Obj,wd_string(number));
        PUT(column,"setTitle:",wd_string(titles[i]));
        FLAG(column,"setEditable:",false);
        A1(void,column,"setWidth:",double,widths[i]);
        PUT(table,"addTableColumn:",column);
        wd_drop(column);
    }
    PUT(table,"setDataSource:",mac.delegate);
    PUT(table,"setDelegate:",mac.delegate);
    PUT(scroll,"setDocumentView:",table);
    view(scroll,rect);
    wd_drop(table);
    wd_drop(scroll);
}

static Obj path_add(Obj folder,const char *part)
{
    return A1(Obj,folder,"stringByAppendingPathComponent:",Obj,wd_string(part));
}

static const char *saved_file(bool create)
{
    Obj folder=path_add(oc.home(),"Library/Application Support/WallpaperDesk");
    if (create && !A4(bool,GET(CLS("NSFileManager"),"defaultManager"),
                     "createDirectoryAtPath:withIntermediateDirectories:attributes:error:",
                     Obj,folder,bool,true,Obj,nullptr,Obj *,nullptr)) return nullptr;
    return A0(const char *,path_add(folder,"current.wdlist"),"fileSystemRepresentation");
}

static bool examples(void)
{
    Obj bundle=GET(CLS("NSBundle"),"mainBundle");
    Obj path=path_add(GET(bundle,"resourcePath"),"examples/Tour.wdlist");
    const char *file=A0(const char *,path,"fileSystemRepresentation");
    return file && album_open(&mac.draft,file);
}

static void open_file(bool list)
{
    Obj panel=GET(CLS("NSOpenPanel"),"openPanel");
    FLAG(panel,"setAllowsMultipleSelection:",!list);
    FLAG(panel,"setCanChooseDirectories:",false);
    FLAG(panel,"setCanChooseFiles:",true);
    Obj types=GET(CLS("NSMutableArray"),"array");
    static const char *const media[]={"jpg","jpeg","png","webp","bmp","mp4","m4v","mov","heic","heif"};
    if (list) PUT(types,"addObject:",wd_string("wdlist"));
    else for (unsigned i=0;i<sizeof(media)/sizeof(*media);i++) PUT(types,"addObject:",wd_string(media[i]));
    PUT(panel,"setAllowedFileTypes:",types);
    if (A0(long,panel,"runModal")!=1) return;
    Obj urls=GET(panel,"URLs");
    unsigned long count=A0(unsigned long,urls,"count");
    if (!count || count>WD_STEPS) { mac_error("Выберите от 1 до 512 файлов."); return; }
    const char *files[WD_STEPS];
    for (unsigned long i=0;i<count;i++) {
        files[i]=mac_file(A1(Obj,urls,"objectAtIndex:",unsigned long,i));
        if (!files[i]) { mac_error("Выберите локальный файл."); return; }
    }
    unsigned start=list ? 0 : mac.draft.plan.deck.count;
    if (!(list ? album_open(&mac.draft,files[0]) : album_append(&mac.draft,files,(unsigned)count))) {
        mac_error("Проверьте пути, форматы и число шагов. Максимум — 512.");
        return;
    }
    reload((int)start);
    mac_info("Выберите шаг, чтобы изменить время или масштаб");
}

static bool valid(void)
{
    if (!mac.draft.plan.deck.count) { mac_error("Добавьте фото или видео."); return false; }
    if (!wd_steps_valid(mac.draft.plan.deck.steps,mac.draft.plan.deck.count,mac.draft.plan.mode)) {
        mac_error("Задайте каждому шагу отдельную минуту начала.");
        return false;
    }
    return true;
}

static void save_file(void)
{
    if (!valid()) return;
    Obj panel=GET(CLS("NSSavePanel"),"savePanel");
    PUT(panel,"setNameFieldStringValue:",wd_string("Сценарий.wdlist"));
    Obj types=A1(Obj,CLS("NSArray"),"arrayWithObject:",Obj,wd_string("wdlist"));
    PUT(panel,"setAllowedFileTypes:",types);
    if (A0(long,panel,"runModal")!=1) return;
    const char *path=mac_file(GET(panel,"URL"));
    if (!album_save(&mac.draft,path)) mac_error("Не удалось записать файл плейлиста.");
    else mac_info("Плейлист сохранён");
}

static void apply(bool preview)
{
    if (!valid()) return;
    WdOptions copy;
    wd_options_init(&copy);
    if (!album_copy(&copy,&mac.draft) || !mac_execute(&copy,preview)) {
        mac_error("Проверьте подключение экрана и список файлов.");
    } else if (!preview) {
        Obj prefs=GET(CLS("NSUserDefaults"),"standardUserDefaults");
        A2(void,prefs,"setInteger:forKey:",long,mac.draft.volume,Obj,wd_string("volume"));
        A2(void,prefs,"setBool:forKey:",bool,!mac.draft.auto_pause,Obj,wd_string("keepPlaying"));
        if (!album_save(&mac.draft,saved_file(true))) mac_error("Показ запущен. Сохранить последний список не удалось.");
    }
    wd_plan_release(&copy.plan);
}

static void show_volume(void)
{
    char text[24];
    snprintf(text,sizeof(text),"%d %%",mac.draft.volume);
    set_string(mac.level,mac.draft.volume ? text : "Выкл.");
}

static Obj export_choice(Obj panel,double y,const char *const *labels,int count,int index)
{
    Obj item=A2(Obj,GET(CLS("NSPopUpButton"),"alloc"),"initWithFrame:pullsDown:",Box,box(0,y,310,30),bool,false);
    for (int i=0;i<count;i++) PUT(item,"addItemWithTitle:",wd_string(labels[i]));
    select_at(item,index);
    PUT(panel,"addSubview:",item);
    wd_drop(item);
    return item;
}

static void export_thread(void *context)
{
    (void)context;
    export_job.result=wd_export(&export_job.work);
}

void mac_cancel_export(void)
{
    mac_compare_command(COMPARE_CLOSE);
    if (export_job.group) {
        atomic_store(&export_job.work.cancel,true);
        dispatch_group_wait(export_job.group,DISPATCH_TIME_FOREVER);
        dispatch_release(export_job.group);
        export_job.group=nullptr;
    }
    free(export_job.work.path);
    free(export_job.work.comparison);
    free(export_job.source);
    export_job.work=(WdExport){};
    export_job.source=nullptr;
}

void mac_export_cancel_preview(void)
{
    if (export_job.group && export_job.work.comparison) atomic_store(&export_job.work.cancel,true);
}

static void export_tick(void *context)
{
    (void)context;
    if (!export_job.group) return;
    Obj pool=NEW("NSAutoreleasePool");
    WdComparison *pair=export_job.work.comparison;
    if (dispatch_group_wait(export_job.group,DISPATCH_TIME_NOW)) {
        if (!pair) {
            char text[64];
            snprintf(text,sizeof(text),"Отмена · %d %%",atomic_load(&export_job.work.permille)/10);
            PUT(mac.upscale,"setTitle:",wd_string(text));
        }
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,(pair ? 32 : 150)*NSEC_PER_MSEC),dispatch_get_main_queue(),
                         nullptr,export_tick);
    } else {
        dispatch_release(export_job.group);
        export_job.group=nullptr;
        bool success=export_job.result==WD_EXPORT_READY;
        if (pair) {
            export_job.work.comparison=nullptr;
            if (!atomic_load(&export_job.work.cancel))
                mac_compare_result(pair,export_job.work.width,export_job.work.height,
                                   success ? nullptr : wd_export_message(export_job.result));
            free(pair);
        } else {
            PUT(mac.upscale,"setTitle:",wd_string(success ? "Копия готова" : "Апскейл видео"));
            PUT(mac.upscale,"setToolTip:",wd_string(success ? export_job.work.path :
                "Создать отдельную копию видео на этом Mac"));
            mac_info(success && export_job.work.cached ? "Использована готовая копия" : wd_export_message(export_job.result));
        }
        int i=mac.selected;
        FLAG(mac.upscale,"setEnabled:",export_job.work.path ||
             (i>=0 && (unsigned)i<mac.draft.plan.deck.count && mac.draft.video[i]));
    }
    wd_drop(pool);
}

bool mac_export_start(int item,int target,int detail,int sample)
{
    WdPlan *plan=&mac.draft.plan;
    if (export_job.group || export_job.work.path || item<0 || (unsigned)item>=plan->deck.count ||
        !mac.draft.video[item] || !plan->paths[item] || (unsigned)target>=WD_EXPORT_CHOICES ||
        (unsigned)detail>=WD_DETAIL_COUNT || sample < -1 || sample>2) return false;
    char *source=strdup(plan->paths[item]);
    WdComparison *pair=sample<0 ? nullptr : malloc(sizeof(WdComparison));
    if (!source || (sample>=0 && !pair) || !(export_job.group=dispatch_group_create())) {
        free(source);
        free(pair);
        return false;
    }
    free(export_job.source);
    export_job.source=source;
    export_job.step=item;
    export_job.work=(WdExport){.input=source,.target=target,.detail=(WdDetail)detail,
                               .comparison=pair,.sample=sample<0 ? 0u : (unsigned)sample};
    if (target==WD_EXPORT_SCREEN) {
        Obj screen=mac_screen(mac.draft.screen);
        if (screen) {
            Extent size=wd_box(screen,"frame").size;
            export_job.work.screen=wd_export_pixels(size.w,size.h,A0(double,screen,"backingScaleFactor"));
        }
        export_job.work.fit=plan->deck.steps[item].fit;
    }
    if (pair) FLAG(mac.upscale,"setEnabled:",false);
    dispatch_group_async_f(export_job.group,dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW,0),
                           nullptr,export_thread);
    export_tick(nullptr);
    return true;
}

static void upscale(void)
{
    if (export_job.group) {
        atomic_store(&export_job.work.cancel,true);
        return;
    }
    int i=mac.selected;
    WdPlan *plan=&mac.draft.plan;
    if (!commit_step()) return;
    if (export_job.work.path) {
        bool match=i>=0 && i==export_job.step && (unsigned)i<plan->deck.count &&
                   plan->paths[i] && !strcmp(export_job.source,plan->paths[i]);
        Obj alert=NEW("NSAlert");
        PUT(alert,"setMessageText:",wd_string("Копия готова"));
        PUT(alert,"setInformativeText:",wd_string(export_job.work.path));
        (void)A1(Obj,alert,"addButtonWithTitle:",Obj,wd_string(match ? "Использовать в этом шаге" : "Добавить в конец"));
        (void)A1(Obj,alert,"addButtonWithTitle:",Obj,wd_string("Оставить как есть"));
        (void)A1(Obj,alert,"addButtonWithTitle:",Obj,wd_string("Показать в Finder"));
        long response=A0(long,alert,"runModal");
        wd_drop(alert);
        if (response==1002) {
            Obj workspace=GET(CLS("NSWorkspace"),"sharedWorkspace");
            (void)A2(bool,workspace,"selectFile:inFileViewerRootedAtPath:",Obj,
                     wd_string(export_job.work.path),Obj,wd_string(""));
            return;
        }
        if (response==1000) {
            if (match) {
                free(plan->paths[i]);
                plan->paths[i]=export_job.work.path;
                export_job.work.path=nullptr;
            } else {
                const char *path=export_job.work.path;
                if (!album_append(&mac.draft,&path,1)) { mac_error("Проверьте размер плейлиста."); return; }
                i=(int)plan->deck.count-1;
            }
            mac_info("Копия выбрана. Оригинал сохранён.");
        }
        free(export_job.work.path);
        export_job.work.path=nullptr;
        PUT(mac.upscale,"setTitle:",wd_string("Апскейл видео"));
        PUT(mac.upscale,"setToolTip:",wd_string("Создать отдельную копию видео на этом Mac"));
        reload(i);
        return;
    }
    if (i<0 || (unsigned)i>=plan->deck.count || !mac.draft.video[i] || !plan->paths[i]) return;
    Obj alert=NEW("NSAlert");
    PUT(alert,"setMessageText:",wd_string("Апскейл видео"));
    PUT(alert,"setInformativeText:",wd_string("На этом Mac будет создана копия MP4. Оригинал сохранится. Для некоторых форматов нужен FFmpeg."));
    (void)A1(Obj,alert,"addButtonWithTitle:",Obj,wd_string("Создать копию"));
    (void)A1(Obj,alert,"addButtonWithTitle:",Obj,wd_string("Отмена"));
    (void)A1(Obj,alert,"addButtonWithTitle:",Obj,wd_string("Сравнить кадр"));
    Obj panel=A1(Obj,GET(CLS("NSView"),"alloc"),"initWithFrame:",Box,box(0,0,310,72));
    Obj size=export_choice(panel,40,mac_sizes,WD_EXPORT_CHOICES,WD_EXPORT_SCREEN);
    Obj detail=export_choice(panel,3,mac_details,WD_DETAIL_COUNT,1);
    PUT(alert,"setAccessoryView:",panel);
    long response=A0(long,alert,"runModal");
    int target=selected(size),sharpness=selected(detail);
    wd_drop(panel);
    wd_drop(alert);
    if (response==1002) mac_compare_open(i,target,sharpness);
    else if (response==1000 && !mac_export_start(i,target,sharpness,-1)) mac_error("Не удалось запустить обработку.");
}

void mac_command(long command)
{
    if (command>=COMPARE_SIZE && command<=COMPARE_CLOSE) { mac_compare_command(command); return; }
    if (mac.proof_window) return;
    if (mac.syncing) return;
    if (command==UPSCALE) { upscale(); return; }
    if (command==TIMING) {
        int i=selected(mac.fade);
        if (i<0 || i>=FADE_COUNT) return;
        mac.draft.fade_ms=fades[i];
        mac.draft.sync_hidden=A0(long,mac.sync,"state")==1;
        Obj prefs=GET(CLS("NSUserDefaults"),"standardUserDefaults");
        A2(void,prefs,"setInteger:forKey:",long,mac.draft.fade_ms,Obj,wd_string("fadeMs"));
        A2(void,prefs,"setBool:forKey:",bool,!mac.draft.sync_hidden,Obj,wd_string("freezeHidden"));
        for (int j=0;j<=WD_MAX_OUTPUTS;j++) if (mac.hosts[j].window)
            stage_timing(&mac.hosts[j].stage,mac.draft.fade_ms,mac.draft.sync_hidden);
        return;
    }
    mac.draft.screen=selected(mac.screens)+1;
    mac.draft.auto_pause=A0(long,mac.automatic,"state")==1;
    if (command==UNLOAD_AFTER) {
        int position=selected(mac.unload);
        if (position<0 || position>=DELAY_COUNT) return;
        mac.draft.unload_seconds=delays[position];
        A2(void,GET(CLS("NSUserDefaults"),"standardUserDefaults"),"setInteger:forKey:",
           long,mac.draft.unload_seconds,Obj,wd_string("unloadSeconds"));
        for (int i=0;i<=WD_MAX_OUTPUTS;i++) {
            if (mac.hosts[i].window) stage_unload_after(&mac.hosts[i].stage,mac.draft.unload_seconds);
        }
        return;
    }
    if (command==VOLUME) {
        mac.draft.volume=(int)(A0(double,mac.volume,"doubleValue")+0.5);
        mac_audio(mac.draft.volume);
        show_volume();
        return;
    }
    if (command==SELECT_DISPLAY) {
        mac_select_screen(mac.draft.screen);
        return;
    }
    if (command!=REMOVE && !commit_step()) return;
    unsigned index=(unsigned)mac.selected;
    switch (command) {
        case SAVE_STEP: reload(mac.selected); break;
        case ADD_FILES: open_file(false); break;
        case IMPORT_FILE: open_file(true); break;
        case EXPORT_FILE: save_file(); break;
        case EXAMPLE:
            if (examples()) reload(0);
            else mac_error("Не найдена папка примеров приложения.");
            break;
        case ORDER:
            album_order(&mac.draft,selected(mac.mode));
            reload(mac.selected);
            break;
        case MOVE_UP: case MOVE_DOWN: {
            int move=command==MOVE_UP ? -1 : 1;
            if (album_move(&mac.draft,index,move)) reload(mac.selected+move);
            break;
        }
        case REPEAT:
            if (album_repeat(&mac.draft,index)) reload(mac.selected+1);
            else mac_info("Выберите шаг для повторения. Предел — 512 шагов");
            break;
        case REMOVE:
            if (album_remove(&mac.draft,index)) reload(mac.selected);
            break;
        case SYSTEM_PHOTO:
            if (index>=mac.draft.plan.deck.count || mac.draft.video[index])
                mac_error("Для системного фона выберите фотографию.");
            else if (mac_system_photo(mac.draft.plan.paths[index],mac.draft.screen))
                mac_info("Фотография установлена в настройках macOS");
            else mac_error("macOS не удалось установить фотографию.");
            break;
        case PREVIEW: case APPLY: apply(command==PREVIEW); break;
    }
}

void mac_displays(void)
{
    int was=selected(mac.screens);
    ACTION(mac.screens,"removeAllItems");
    for (int i=1;i<=WD_MAX_OUTPUTS;i++) {
        Obj screen=mac_screen(i);
        if (!screen) break;
        char title[1024];
        const char *name=A0(const char *,GET(screen,"localizedName"),"UTF8String");
        snprintf(title,sizeof(title),"%d · %s",i,name ? name : "Экран");
        PUT(mac.screens,"addItemWithTitle:",wd_string(title));
    }
    int count=(int)A0(long,mac.screens,"numberOfItems");
    if (count) select_at(mac.screens,was>=0 && was<count ? was : 0);
    mac.draft.screen=selected(mac.screens)+1;
}

static void create_editor(void)
{
    mac.selected=-1;
    mac.syncing=true;
    Obj prefs=GET(CLS("NSUserDefaults"),"standardUserDefaults");
    if (!mac.draft.plan.deck.count) {
        const char *file=saved_file(false);
        if (!file || !album_open(&mac.draft,file)) examples();
    }
    long level=A1(long,prefs,"integerForKey:",Obj,wd_string("volume"));
    mac.draft.volume=level>=0 && level<=100 ? (int)level : 0;
    mac.draft.auto_pause=!A1(bool,prefs,"boolForKey:",Obj,wd_string("keepPlaying"));
    mac.window=mac_window(box(0,0,856,604),1|2|4,"WallpaperDesk");
    ACTION(mac.window,"center");
    label("WallpaperDesk",box(24,564,300,32),24,true);
    label("Разработчик — KodKalcor   ·   Издатель — VARNETH INTERACTIVE",box(24,545,480,18),12,false);
    button("О программе",ABOUT,box(513,551,142,34));
    mac.updates=button("Обновления",UPDATES,box(659,551,176,34));
    button("Добавить…",ADD_FILES,box(19,506,123,32));
    button("Открыть…",IMPORT_FILE,box(141,506,118,32));
    button("Сохранить…",EXPORT_FILE,box(257,506,130,32));
    button("Примеры",EXAMPLE,box(386,506,111,32));
    label("Порядок",box(568,511,78,20),13,false);
    mac.mode=choice(box(635,506,199,30),modes,WD_PRESET_COUNT,ORDER);
    make_table();
    label("Настройки шага",box(576,461,258,23),16,true);
    label("Длительность, с",box(576,425,136,18),13,false);
    mac.seconds=field(box(719,421,111,25),"0","0–86400");
    label("0 — до конца видео или 60 с для фото",box(576,399,258,18),11,false);
    label("Время начала",box(576,365,136,18),13,false);
    mac.minute=field(box(719,361,111,25),"00:00","ЧЧ:ММ");
    label("Масштаб",box(576,326,107,18),13,false);
    mac.fit=choice(box(656,320,178,30),fits,WD_FIT_COUNT,SAVE_STEP);
    button("Выше",MOVE_UP,box(571,273,126,32));
    button("Ниже",MOVE_DOWN,box(702,273,133,32));
    button("Повторить",REPEAT,box(571,234,126,32));
    button("Удалить",REMOVE,box(702,234,133,32));
    label("Экран",box(24,176,68,20),13,true);
    mac.screens=choice(box(82,170,284,30),nullptr,0,SELECT_DISPLAY);
    mac_displays();
    label("Громкость",box(397,176,100,20),13,true);
    mac.volume=NEW("NSSlider");
    A1(void,mac.volume,"setMinValue:",double,0.0);
    A1(void,mac.volume,"setMaxValue:",double,100.0);
    A1(void,mac.volume,"setDoubleValue:",double,mac.draft.volume);
    FLAG(mac.volume,"setContinuous:",true);
    bind(mac.volume,VOLUME);
    view(mac.volume,box(488,172,270,24));
    wd_drop(mac.volume);
    mac.level=label("",box(766,176,64,18),13,false);
    show_volume();
    mac.automatic=A3(Obj,CLS("NSButton"),"checkboxWithTitle:target:action:",Obj,
        wd_string("Автопауза"),Obj,nullptr,Sel,nullptr);
    A1(void,mac.automatic,"setState:",long,mac.draft.auto_pause ? 1 : 0);
    PUT(mac.automatic,"setToolTip:",wd_string("Приостанавливать видео, когда фон перекрыт окнами"));
    view(mac.automatic,box(24,129,140,26));
    label("Переход",box(174,132,76,20),13,false);
    mac.fade=choice(box(247,126,112,30),fade_names,FADE_COUNT,TIMING);
    Obj duration=A1(Obj,prefs,"objectForKey:",Obj,wd_string("fadeMs"));
    long fade=duration ? A0(long,duration,"integerValue") : WD_FADE_DEFAULT;
    int fi=5;
    for (int i=0;i<FADE_COUNT;i++) if (fades[i]==fade) fi=i;
    select_at(mac.fade,fi);
    mac.draft.fade_ms=fades[fi];
    button("Назад",PREVIOUS,box(372,126,97,32));
    button("Пауза / Пуск",PAUSE,box(470,126,136,32));
    button("Дальше",NEXT,box(606,126,108,32));
    button("Стоп",STOP,box(717,126,118,32));
    mac.editor_status=label("Задайте порядок показа и выберите экран",box(24,3,804,18),12,false);
    mac.sync=A3(Obj,CLS("NSButton"),"checkboxWithTitle:target:action:",Obj,
        wd_string("Учитывать время, пока обои скрыты"),Obj,nullptr,Sel,nullptr);
    mac.draft.sync_hidden=!A1(bool,prefs,"boolForKey:",Obj,wd_string("freezeHidden"));
    A1(void,mac.sync,"setState:",long,mac.draft.sync_hidden ? 1 : 0);
    bind(mac.sync,TIMING);
    view(mac.sync,box(24,77,383,26));
    label("Выгружать видео при автопаузе",box(425,80,260,20),13,false);
    mac.unload=choice(box(687,74,148,30),delay_labels,DELAY_COUNT,UNLOAD_AFTER);
    PUT(mac.unload,"setToolTip:",wd_string("Задержка для всех экранов. Ручная пауза сохраняет текущий кадр."));
    Obj saved=A1(Obj,prefs,"objectForKey:",Obj,wd_string("unloadSeconds"));
    long wanted=saved ? A0(long,saved,"integerValue") : WD_UNLOAD_DEFAULT;
    int position=0;
    for (int i=0;i<DELAY_COUNT;i++) if (delays[i]==WD_UNLOAD_DEFAULT) position=i;
    for (int i=0;i<DELAY_COUNT;i++) if (delays[i]==wanted) position=i;
    mac.draft.unload_seconds=delays[position];
    select_at(mac.unload,position);
    Obj system=button("Установить фото в macOS",SYSTEM_PHOTO,box(19,23,244,36));
    PUT(system,"setToolTip:",wd_string("Поменять системный фон. Фотография останется после закрытия приложения."));
    mac.upscale=button("Апскейл видео",UPSCALE,box(270,23,191,36));
    PUT(mac.upscale,"setToolTip:",wd_string("Создать отдельную копию видео на этом Mac"));
    button("Просмотр",PREVIEW,box(510,23,138,36));
    Obj start=button("Применить обои",APPLY,box(651,23,184,36));
    PUT(start,"setKeyEquivalent:",wd_string("\r"));
    mac.syncing=false;
    reload(0);
}

void mac_show(void)
{
    mac.interactive=true;
    (void)A1(bool,mac.app,"setActivationPolicy:",long,0);
    if (!mac.window) create_editor();
    mac_update_activity();
    FLAG(mac.app,"activateIgnoringOtherApps:",true);
    PUT(mac.window,"makeKeyAndOrderFront:",nullptr);
}
