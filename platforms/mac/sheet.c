#include "desk.h"
#include "sheet.h"
#include "proof.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const mac_sizes[]={"Увеличить в 2 раза","HD · 720p","Full HD · 1080p","QHD · 1440p","4K · 2160p",
                              "По выбранному экрану"};
const char *const mac_details[]={"Мягко","Баланс","Чётко"};
static const char *const moments[]={"Начало · 15 %","Середина · 50 %","Конец · 85 %"};

typedef struct {
    WdProof proof;
    Obj viewport,slide,size,detail,point,zoom,hint,create;
    char *source;
    int item;
    bool full,busy;
} Sheet;

static Sheet sheet;

static void attach(Obj item,Box position)
{
    A1(void,item,"setFrame:",Box,position);
    PUT(GET(mac.proof_window,"contentView"),"addSubview:",item);
}

static Obj label(const char *text,Box position)
{
    Obj item=A1(Obj,CLS("NSTextField"),"labelWithString:",Obj,wd_string(text));
    A1(void,item,"setLineBreakMode:",long,4);
    attach(item,position);
    return item;
}

static void bind(Obj item,long code)
{
    PUT(item,"setTarget:",mac.delegate);
    A1(void,item,"setAction:",Sel,SEL("command:"));
    A1(void,item,"setTag:",long,code);
}

static Obj button(const char *title,long command,Box rect)
{
    Obj item=A3(Obj,CLS("NSButton"),"buttonWithTitle:target:action:",Obj,wd_string(title),
                Obj,mac.delegate,Sel,SEL("command:"));
    A1(void,item,"setTag:",long,command);
    attach(item,rect);
    return item;
}

static Obj menu(const char *const *labels,int length,int selected,long code,Box rect)
{
    Obj item=A2(Obj,GET(CLS("NSPopUpButton"),"alloc"),"initWithFrame:pullsDown:",Box,rect,bool,false);
    for (int i=0;i<length;i++) PUT(item,"addItemWithTitle:",wd_string(labels[i]));
    A1(void,item,"selectItemAtIndex:",long,selected);
    bind(item,code);
    attach(item,rect);
    wd_drop(item);
    return item;
}

static void move(void)
{
    if (!sheet.proof.width) return;
    double zoom=sheet.full ? A0(double,mac.proof_window,"backingScaleFactor") : 0;
    wd_proof_move(&sheet.proof,wd_box(sheet.viewport,"bounds").size,
                  A0(double,sheet.slide,"doubleValue"),zoom);
}

static void hide(void)
{
    Obj panel=mac.proof_window;
    if (!panel) return;
    mac.proof_window=nullptr;
    if (sheet.busy) mac_export_cancel_preview();
    wd_proof_clear(&sheet.proof);
    free(sheet.source);
    sheet=(Sheet){};
    PUT(panel,"setDelegate:",nullptr);
    PUT(mac.window,"endSheet:",panel);
    ACTION(panel,"autorelease");
}

static void controls(bool busy)
{
    sheet.busy=busy;
    FLAG(sheet.size,"setEnabled:",!busy);
    FLAG(sheet.point,"setEnabled:",!busy);
    FLAG(sheet.detail,"setEnabled:",!busy);
    FLAG(sheet.slide,"setEnabled:",sheet.proof.width>0);
    FLAG(sheet.zoom,"setEnabled:",sheet.proof.width>0);
    FLAG(sheet.create,"setEnabled:",!busy && sheet.proof.width>0);
}

void mac_compare_result(const WdComparison *pair,int width,int height,const char *error)
{
    if (!mac.proof_window || !sheet.busy) return;
    char hint[180];
    if (!error) {
        if (wd_proof_show(&sheet.proof,GET(sheet.viewport,"layer"),pair)) {
            move();
            snprintf(hint,sizeof(hint),"%d×%d · До сжатия H.264. Двигайте ползунок под кадром.",width,height);
        } else error="Не удалось показать кадр.";
    }
    PUT(sheet.hint,"setStringValue:",wd_string(error ? error : hint));
    controls(false);
}

static int selected(Obj item) { return (int)A0(long,item,"indexOfSelectedItem"); }

void mac_compare_command(long command)
{
    if (!mac.proof_window) return;
    if (command==COMPARE_CLOSE) { hide(); return; }
    if (command==COMPARE_MOVE || command==COMPARE_ZOOM) {
        if (command==COMPARE_ZOOM) {
            sheet.full=!sheet.full;
            PUT(sheet.zoom,"setTitle:",wd_string(sheet.full ? "Целиком" : "1:1"));
        }
        move();
        return;
    }
    if (sheet.busy) return;
    int i=sheet.item,target=selected(sheet.size),detail=selected(sheet.detail);
    WdPlan *plan=&mac.draft.plan;
    if (i!=mac.selected || i<0 || (unsigned)i>=plan->deck.count || !mac.draft.video[i] ||
        !plan->paths[i] || strcmp(sheet.source,plan->paths[i])) {
        hide();
        mac_info("Выберите исходное видео ещё раз.");
        return;
    }
    if (command==COMPARE_CREATE) {
        if (!sheet.proof.width) return;
        hide();
        if (!mac_export_start(i,target,detail,-1)) mac_info("Не удалось запустить обработку.");
        return;
    }
    wd_proof_clear(&sheet.proof);
    controls(true);
    PUT(sheet.hint,"setStringValue:",wd_string("Подготовка кадра…"));
    if (!mac_export_start(i,target,detail,selected(sheet.point)))
        mac_compare_result(nullptr,0,0,"Не удалось запустить сравнение.");
}

void mac_compare_open(int item,int target,int detail)
{
    if (mac.proof_window || item<0 || (unsigned)item>=mac.draft.plan.deck.count ||
        !mac.draft.plan.paths[item]) return;
    sheet.source=strdup(mac.draft.plan.paths[item]);
    if (sheet.source) mac.proof_window=mac_window(box(0,0,696,554),1,"Сравнение кадра");
    if (!mac.proof_window) {
        free(sheet.source);
        sheet=(Sheet){};
        mac_info("Не удалось открыть сравнение.");
        return;
    }
    sheet.item=item;
    label("Обычное увеличение",box(22,518,310,22));
    Obj right=label("После апскейла",box(371,518,303,22));
    A1(void,right,"setAlignment:",long,1);
    sheet.viewport=NEW("NSView");
    FLAG(sheet.viewport,"setWantsLayer:",true);
    attach(sheet.viewport,box(24,151,648,362));
    wd_drop(sheet.viewport);
    sheet.slide=NEW("NSSlider");
    A1(void,sheet.slide,"setMinValue:",double,0.0);
    A1(void,sheet.slide,"setMaxValue:",double,1.0);
    A1(void,sheet.slide,"setDoubleValue:",double,0.5);
    FLAG(sheet.slide,"setContinuous:",true);
    PUT(sheet.slide,"setAccessibilityLabel:",wd_string("Граница до и после обработки"));
    bind(sheet.slide,COMPARE_MOVE);
    attach(sheet.slide,box(22,114,559,28));
    wd_drop(sheet.slide);
    sheet.zoom=button("1:1",COMPARE_ZOOM,box(584,111,94,34));
    sheet.hint=label("",box(24,87,648,21));
    sheet.point=menu(moments,3,1,COMPARE_POINT,box(17,51,200,30));
    sheet.size=menu(mac_sizes,WD_EXPORT_CHOICES,target,COMPARE_SIZE,box(222,51,250,30));
    sheet.detail=menu(mac_details,WD_DETAIL_COUNT,detail,COMPARE_DETAIL,box(477,51,201,30));
    Obj cancel=button("Закрыть",COMPARE_CLOSE,box(17,9,119,35));
    PUT(cancel,"setKeyEquivalent:",wd_string("\033"));
    sheet.create=button("Создать копию",COMPARE_CREATE,box(496,9,182,35));
    // AppKit runs the sheet on the ordinary event loop, so the main queue
    // can publish the frame and Cancel can interrupt the decoder at any time.
    A2(void,mac.window,"beginSheet:completionHandler:",Obj,mac.proof_window,Obj,nullptr);
    mac_compare_command(COMPARE_POINT);
}
