#pragma once
#include "options.h"

typedef struct WdGst WdGst;
// All calls, including the bus drain, are made by the player event loop.
WdGst *wd_gst_open(const WdOptions *options,int index,unsigned long layer);
int wd_gst_fd(const WdGst *gst);
bool wd_gst_update(WdGst *gst,bool *ready,uint64_t *duration);
bool wd_gst_pause(WdGst *gst,bool paused);
void wd_gst_volume(WdGst *gst,int level);
void wd_gst_close(WdGst *gst);
