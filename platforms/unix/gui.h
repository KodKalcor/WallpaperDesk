#pragma once
#include "options.h"

#ifdef WD_GTK
int wd_gui(const char *executable,WdOptions *initial);
#endif

enum { WD_EXIT_SHELL=3 };
enum { WD_READY_STEP,WD_HELD,WD_RESUME,WD_BAD_STEP,WD_BAD_SESSION,WD_PLASMA_WAIT,WD_RELEASED,WD_HIDDEN };
typedef struct { uint16_t code,position; } WdEvent;
// Panel -> controller datagrams. A single byte is a volume change.
typedef struct { uint16_t automatic,seconds,sync_hidden,fade_ms; } WdPauseSettings;
