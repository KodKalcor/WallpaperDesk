#pragma once
#include "control.h"

// Only the frame probe can call the controller's WinEvent and timer handlers.
void wd_clock_handlers(WINEVENTPROC *event,WNDPROC *window);
bool wd_clock_open(void);
bool wd_clock_change(bool cover);
bool wd_clock_drag(void);
void wd_clock_close(void);
int wd_clock_panels(WCHAR *name);
