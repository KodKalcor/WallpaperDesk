#pragma once
#include "options.h"

typedef struct WdGst WdGst;
// All calls, including the bus drain, are made by the player event loop.
WdGst *wd_gst_open(const WdOptions *options,int index,unsigned long layer,uint64_t start_ms);
uint64_t wd_gst_position(WdGst *gst);
int wd_gst_fd(const WdGst *gst);
bool wd_gst_update(WdGst *gst,bool *ready,uint64_t *duration);
bool wd_gst_pause(WdGst *gst,bool paused);
bool wd_gst_seek(WdGst *gst,uint64_t position);
void wd_gst_volume(WdGst *gst,unsigned level,unsigned gain);
void wd_gst_close(WdGst *gst);
