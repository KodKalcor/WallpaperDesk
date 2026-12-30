#pragma once
#include "core.h"

typedef struct {
    WdUpdateMode mode;
    bool busy,available,confirming;
    const char *description,*action,*accept;
    char status[768];
} WdUpdateView;

typedef enum {
    WD_NOTICE_ACTION, WD_NOTICE_ACCEPT, WD_NOTICE_CANCEL, WD_NOTICE_LATER
} WdNoticeAction;

// Called on the main queue. A path is supplied only once, on a separate
// user request and after rechecking the file on the worker.
typedef void (*WdShowUpdate)(const WdUpdateView *view,const char *verified);
void wd_updates_active(bool active,WdShowUpdate notify);
void wd_updates_mode(long mode);
void wd_updates_click(WdNoticeAction action);
void wd_updates_hide(void);
void wd_updates_refresh(void);
