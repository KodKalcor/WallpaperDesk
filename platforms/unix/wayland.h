#pragma once
#include "options.h"

typedef struct WdLayer WdLayer;
WdLayer *wd_layer_photo(const char *output,const char *path,WdFit fit);
int wd_layer_fd(WdLayer *layer);
bool wd_layer_process(WdLayer *layer);
void wd_layer_close(WdLayer *layer);

WdLayer *wd_layer_video(const WdOptions *o,int index);
int wd_layer_movie_fd(const WdLayer *layer);
bool wd_layer_update(WdLayer *layer,bool *ready,uint64_t *duration);
bool wd_layer_hidden(const WdLayer *layer,uint64_t now);
void wd_layer_pause(WdLayer *layer,bool paused);
void wd_layer_volume(WdLayer *layer,int level);
