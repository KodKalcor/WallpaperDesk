#pragma once
#include "win.h"

typedef struct {
    HWND owner, icons, worker, parent;
    DWORD pid;
    bool raised;
} WdDesktop;

bool wd_desktop(WdDesktop *target, bool request_layer);
HWND wd_window(WdDesktop *target, const WCHAR *class_name, WdRect bounds, void *data,bool translucent);
bool wd_reveal(HWND window, const WdDesktop *target);
void wd_visibility(const WdOutput *outputs, int count, bool *covered, bool *fullscreen);
