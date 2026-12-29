#pragma once
#include "deck.h"

// UTF-8 interchange format. File paths are resolved by the platform adapter.
enum { WD_PLAN_LIMIT=4*1024*1024 };

typedef struct {
    WdDeck deck;
    WdOrder mode;
    WdTrigger trigger;
    char *paths[WD_STEPS];
} WdPlan;

int wd_plan_preset(const WdPlan *plan);
bool wd_plan_choose(WdPlan *plan,int preset);
const char *wd_trigger_line(WdTrigger trigger);
int wd_plan_order(const char *text);
int wd_plan_fit(const char *text);
int wd_plan_time(const char *text);
int wd_decimal(const char *text,unsigned maximum);
const char *wd_order_text(WdOrder mode);
const char *wd_fit_text(WdFit fit);
bool wd_plan_add(WdPlan *plan,const char *path,unsigned seconds,unsigned minute,WdFit fit);
bool wd_plan_parse(WdPlan *plan,char *data);
void wd_plan_release(WdPlan *plan);
