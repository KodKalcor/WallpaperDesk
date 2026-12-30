#include "mobile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void present(Obj controller)
{
    A3(void,ui.controller,"presentViewController:animated:completion:",Obj,controller,bool,true,Obj,nullptr);
    wd_drop(controller);
}

void mobile_choose(bool plan)
{
    Obj types=GET(CLS("NSMutableArray"),"array");
    Obj data=wd_constant("UTTypeData"),image=wd_constant("UTTypeImage"),movie=wd_constant("UTTypeMovie");
    if (!data || !image || !movie) { mobile_message("Типы документов недоступны."); return; }
    if (plan) PUT(types,"addObject:",data);
    else {
        PUT(types,"addObject:",image);
        PUT(types,"addObject:",movie);
    }
    Obj picker=A2(Obj,GET(CLS("UIDocumentPickerViewController"),"alloc"),
                  "initForOpeningContentTypes:asCopy:",Obj,types,bool,true);
    if (!picker) { mobile_message("Не удалось открыть «Файлы»."); return; }
    ui.picking_plan=plan;
    PUT(picker,"setDelegate:",ui.delegate);
    FLAG(picker,"setAllowsMultipleSelection:",!plan);
    present(picker);
}

typedef struct {
    WdOptions draft;
    Obj owner,urls,documents,examples;
    unsigned first;
    bool plan,ok;
} Selection;

static void imported(void *context)
{
    Selection *s=context;
    Obj pool=NEW("NSAutoreleasePool");
    if (ui.connected && s->owner==ui.delegate) {
        ui.busy=false;
        if (s->ok) {
            album_take(&ui.draft,&s->draft);
            mobile_refresh(s->first);
            mobile_message("Готово. Для запуска нажмите «Применить».");
        } else mobile_message(s->plan ? "Сначала добавьте файлы из плейлиста." :
                                "Не удалось добавить файлы. Проверьте формат и место.");
    }
    wd_plan_release(&s->draft.plan);
    wd_drop(s->urls);
    wd_drop(s->documents);
    wd_drop(s->examples);
    wd_drop(s->owner);
    free(s);
    wd_drop(pool);
}

static Obj source(Selection *s,unsigned index)
{
    Obj url=A1(Obj,s->urls,"objectAtIndex:",unsigned long,index);
    return A0(bool,url,"isFileURL") ? GET(url,"path") : nullptr;
}

// The system picker returns a temporary, private copy. Never replace a
// previously imported file, including ones referenced by a running snapshot.
static Obj import_file(Selection *s,Obj file,Obj *created)
{
    if (!file) return nullptr;
    Obj name=GET(file,"lastPathComponent");
    const char *leaf=path_of(name);
    struct stat input;
    if (!path_of(file) || !leaf || !*leaf || !strcmp(leaf,".") || !strcmp(leaf,"..") || strpbrk(leaf,"\\/:\t\r\n") ||
        lstat(path_of(file),&input)!=0 || !S_ISREG(input.st_mode) || input.st_size<=0) return nullptr;
    Obj manager=GET(CLS("NSFileManager"),"defaultManager");
    for (unsigned n=0;n<10000;n++) {
        char label[1200];
        if (n) snprintf(label,sizeof(label),"%u-%s",n,leaf);
        Obj dest=child_path(s->documents,n ? label : leaf);
        struct stat st;
        if (!dest || !path_of(dest)) return nullptr;
        if (!lstat(path_of(dest),&st)) {
            if (S_ISREG(st.st_mode) && input.st_size==st.st_size &&
                ((input.st_dev==st.st_dev && input.st_ino==st.st_ino) ||
                 A2(bool,manager,"contentsEqualAtPath:andPath:",Obj,file,Obj,dest))) return dest;
            continue;
        }
        if (!A3(bool,manager,"copyItemAtPath:toPath:error:",Obj,file,Obj,dest,Obj *,nullptr)) return nullptr;
        *created=dest;
        return dest;
    }
    return nullptr;
}

static void import_work(void *context)
{
    Selection *s=context;
    Obj pool=NEW("NSAutoreleasePool");
    if (s->plan) {
        Obj file=source(s,0);
        s->ok=file && mobile_import(&s->draft,path_of(file),path_of(s->documents),path_of(s->examples));
    } else {
        unsigned count=(unsigned)A0(unsigned long,s->urls,"count");
        const char *paths[WD_STEPS]={};
        Obj created[WD_STEPS]={};
        bool valid=true;
        for (unsigned i=0;i<count && valid;i++) {
            Obj dest=import_file(s,source(s,i),&created[i]);
            valid=dest && (paths[i]=path_of(dest))!=nullptr;
        }
        s->ok=valid && album_append(&s->draft,paths,count);
        if (!s->ok) for (unsigned i=0;i<count;i++) if (created[i]) unlink(path_of(created[i]));
    }
    wd_drop(pool);
    dispatch_async_f(dispatch_get_main_queue(),s,imported);
}

void mobile_picked(Obj self,Sel selector,Obj picker,Obj urls)
{
    (void)selector; (void)picker;
    if (!ui.connected || ui.delegate!=self || ui.busy) return;
    unsigned long count=A0(unsigned long,urls,"count");
    if (!count) return;
    if (count>(ui.picking_plan ? 1u : WD_STEPS-ui.draft.plan.deck.count)) {
        mobile_message("В плейлисте может быть до 512 шагов.");
        return;
    }
    Selection *s=calloc(1,sizeof(*s));
    if (!s || (!ui.picking_plan && !album_copy(&s->draft,&ui.draft))) {
        free(s);
        mobile_message("Недостаточно памяти.");
        return;
    }
    s->owner=wd_keep(self);
    s->documents=wd_keep(ui.documents);
    s->examples=wd_keep(ui.examples);
    s->urls=GET(urls,"copy");
    s->plan=ui.picking_plan;
    s->first=s->draft.plan.deck.count;
    ui.busy=true;
    mobile_message("Открываю файлы…");
    dispatch_async_f(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT,0),s,import_work);
}

static void offer(Obj item,int action)
{
    if (!item || !ui.active) { mobile_message("Не удалось подготовить файл."); return; }
    Obj items=A1(Obj,CLS("NSArray"),"arrayWithObject:",Obj,item);
    Obj sheet=A2(Obj,GET(CLS("UIActivityViewController"),"alloc"),
                 "initWithActivityItems:applicationActivities:",Obj,items,Obj,nullptr);
    if (!sheet) { mobile_message("Не удалось открыть меню обмена."); return; }
    Obj popup=GET(sheet,"popoverPresentationController");
    if (popup) {
        Obj anchor=ui.controls[action];
        PUT(popup,"setSourceView:",anchor);
        A1(void,popup,"setSourceRect:",Box,wd_box(anchor,"bounds"));
    }
    present(sheet);
}

typedef struct {
    Obj owner,file,asset,image;
    MediaTime time;
} Frame;

static void frame_ready(void *context)
{
    Frame *f=context;
    Obj pool=NEW("NSAutoreleasePool");
    if (ui.connected && ui.delegate==f->owner) {
        ui.busy=false;
        Obj image=f->image ? A1(Obj,CLS("UIImage"),"imageWithCGImage:",Obj,f->image) : nullptr;
        offer(image,SHARE);
    }
    if (f->image) oc.release_cf(f->image);
    wd_drop(f->file);
    wd_drop(f->asset);
    wd_drop(f->owner);
    free(f);
    wd_drop(pool);
}

static void extract(void *context)
{
    Frame *f=context;
    Obj pool=NEW("NSAutoreleasePool");
    if (f->asset) {
        Obj generator=A1(Obj,CLS("AVAssetImageGenerator"),"assetImageGeneratorWithAsset:",Obj,f->asset);
        FLAG(generator,"setAppliesPreferredTrackTransform:",true);
        Extent maximum={4096,4096};
        A1(void,generator,"setMaximumSize:",Extent,maximum);
        MediaTime zero={0,1,1,0};
        A1(void,generator,"setRequestedTimeToleranceBefore:",MediaTime,zero);
        A1(void,generator,"setRequestedTimeToleranceAfter:",MediaTime,zero);
        f->image=A3(Obj,generator,"copyCGImageAtTime:actualTime:error:",MediaTime,f->time,
                    MediaTime *,nullptr,Obj *,nullptr);
    } else if (f->file) f->image=stage_image(path_of(f->file),4096);
    wd_drop(pool);
    dispatch_async_f(dispatch_get_main_queue(),f,frame_ready);
}

void mobile_share(bool frame)
{
    if (ui.busy) { mobile_message("Дождитесь окончания обработки."); return; }
    if (!frame) {
        Obj path=child_path(oc.home(),"tmp/WallpaperDesk.wdlist");
        if (mobile_export(&ui.draft,path_of(path))) offer(wd_file_url(path_of(path)),EXPORT);
        else mobile_message("Проверьте время шагов и уникальность имён файлов.");
        return;
    }
    StageLayer *visible=stage.weight>=WD_UNITY/2 && stage.back && stage.back->ready ? stage.back : stage.front;
    if (!visible || !visible->ready || visible->index<0) { mobile_message("Дождитесь первого кадра."); return; }
    Frame *f=calloc(1,sizeof(*f));
    if (!f) { mobile_message("Недостаточно памяти."); return; }
    f->owner=wd_keep(ui.delegate);
    if (visible->movie) {
        f->asset=wd_keep(GET(visible->item,"asset"));
        f->time=wd_time_of(visible->player,"currentTime");
    } else f->file=wd_keep(wd_string(stage.options.plan.paths[visible->index]));
    ui.busy=true;
    dispatch_async_f(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT,0),f,extract);
}
