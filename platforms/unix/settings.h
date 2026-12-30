#pragma once
#include "options.h"

typedef struct {
    WdUpdateMode mode;
    int64_t checked;
    int volume,fade_ms,unload_seconds;
    bool auto_pause,sync_hidden;
} WdUserPrefs;

WdUserPrefs wd_user_read(void);
bool wd_user_write(const WdUserPrefs *prefs);
void wd_user_apply(const WdUserPrefs *prefs,WdOptions *options,int argc,char **argv);
