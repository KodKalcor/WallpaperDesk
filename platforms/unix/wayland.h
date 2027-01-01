#pragma once
#include "options.h"

typedef struct WdLayer WdLayer;
#ifdef WD_NO_WAYLAND
static inline WdLayer *wd_layer_photo(const char *output,const char *path,WdFit fit)
{
    (void)output; (void)path; (void)fit;
    return nullptr;
}
static inline WdLayer *wd_layer_video(const WdOptions *o,int index,uint64_t start_ms)
{
    (void)o; (void)index; (void)start_ms;
    return nullptr;
}
static inline WdLayer *wd_layer_watch(const char *output) { (void)output; return nullptr; }
static inline uint64_t wd_layer_position(WdLayer *w) { (void)w; return 0; }
static inline bool wd_layer_seek(WdLayer *w,uint64_t ms) { (void)w; (void)ms; return false; }
static inline int wd_layer_fd(WdLayer *w) { (void)w; return -1; }
static inline int wd_layer_movie_fd(const WdLayer *w) { (void)w; return -1; }
static inline bool wd_layer_update(WdLayer *w,bool *ready,uint64_t *duration)
{
    (void)w; (void)ready; (void)duration;
    return false;
}
static inline bool wd_layer_hidden(const WdLayer *w,uint64_t now) { (void)w; (void)now; return false; }
static inline bool wd_layer_can_blend(const WdLayer *w) { (void)w; return false; }
static inline bool wd_layer_opacity(WdLayer *w,unsigned opacity) { (void)w; (void)opacity; return false; }
static inline void wd_layer_pause(WdLayer *w,bool paused) { (void)w; (void)paused; }
static inline void wd_layer_volume(WdLayer *w,unsigned level,unsigned gain)
{ (void)w; (void)level; (void)gain; }
static inline void wd_layer_close(WdLayer *w) { (void)w; }
#else
WdLayer *wd_layer_photo(const char *output,const char *path,WdFit fit);
int wd_layer_fd(WdLayer *layer);
bool wd_layer_process(WdLayer *layer);
void wd_layer_close(WdLayer *layer);

WdLayer *wd_layer_video(const WdOptions *o,int index,uint64_t start_ms);
WdLayer *wd_layer_watch(const char *output);
uint64_t wd_layer_position(WdLayer *layer);
bool wd_layer_seek(WdLayer *layer,uint64_t ms);
int wd_layer_movie_fd(const WdLayer *layer);
bool wd_layer_update(WdLayer *layer,bool *ready,uint64_t *duration);
bool wd_layer_hidden(const WdLayer *layer,uint64_t now);
bool wd_layer_can_blend(const WdLayer *w);
bool wd_layer_opacity(WdLayer *w,unsigned opacity);
void wd_layer_pause(WdLayer *layer,bool paused);
void wd_layer_volume(WdLayer *layer,unsigned level,unsigned gain);
#endif
