#pragma once
#include "options.h"

typedef struct WdMovie WdMovie;
struct wl_display;
struct wl_surface;
typedef struct {
    unsigned index;
    struct wl_surface *surface;
    int width,height;
} WdTarget;

WdMovie *wd_movie_open(const WdOptions *o,int index,struct wl_display *display,WdTarget first,uint64_t start_ms);
uint64_t wd_movie_position(WdMovie *movie);
bool wd_movie_gpu(const WdMovie *m);
int wd_movie_fd(const WdMovie *m);
bool wd_movie_update(WdMovie *m,bool *frame,bool *started,uint64_t *duration);
bool wd_movie_render(WdMovie *m,WdTarget target,void *pixels,size_t stride);
void wd_movie_pause(WdMovie *m,bool paused);
bool wd_movie_seek(WdMovie *m,uint64_t position);
void wd_movie_volume(WdMovie *m,unsigned level,unsigned gain);
void wd_movie_forget(WdMovie *m,unsigned target);
void wd_movie_close(WdMovie *m);
