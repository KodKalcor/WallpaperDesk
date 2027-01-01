#pragma once
#include "child.h"
#include "video.h"

void wd_clock_capture(WdVideo *video,unsigned index);
void wd_clock_publish(WdTimings *metrics,bool opening);
void wd_clock_slow_seek(WdTimings *metrics);
