#pragma once
#include "options.h"

// The main loop is the only owner of the X connection.
int wd_x_open(int screen,bool track_fullscreen);
bool wd_x_connect_layer(unsigned long layer);
void wd_x_close(void);
bool wd_x_events(bool *covered,bool *resized);
unsigned long wd_x_layer(void);
unsigned long wd_x_video_window(unsigned long layer);
bool wd_x_video_fit(unsigned long child,int width,int height,WdFit mode);
void wd_x_raise(unsigned long layer);
void wd_x_stage(void);
void wd_x_present(void);
bool wd_x_blend(unsigned long bottom,unsigned long top,unsigned weight);
void wd_x_drop(unsigned long layer);
bool wd_x_photo(unsigned long layer,const char *path,WdFit mode);
bool wd_photo_pixels(const char *path,WdFit mode,int width,int height,uint32_t *pixels);
