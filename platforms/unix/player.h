#pragma once
#include "options.h"
#include "wayland.h"
#include "gstreamer.h"
#include <sys/types.h>

typedef struct {
    pid_t pid;
    int socket,index;
    unsigned long layer;
    unsigned plasma;
    WdLayer *wayland;
    WdGst *gst;
    uint64_t deadline,duration;
    size_t used;
    bool ready,failed,paused,stopped,frame,metadata,discard,closed;
    char line[4096];
} WdPlayer;

#define WD_IDLE_PLAYER ((WdPlayer){.index=-1,.socket=-1})
bool wd_player_open(WdPlayer *p,const WdOptions *o,int index);
int wd_player_fd(const WdPlayer *p);
void wd_player_update(WdPlayer *p,const WdOptions *o,uint64_t now);
void wd_player_activate(WdPlayer *p,const WdOptions *o);
void wd_player_pause(WdPlayer *p,bool pause);
void wd_player_close(WdPlayer *p);
void wd_player_reaped(WdPlayer *p,pid_t pid,int status);
bool wd_set_photo(WdBackend backend,const char *path,WdFit mode);
void wd_player_volume(WdPlayer *p,int previous,int volume);
