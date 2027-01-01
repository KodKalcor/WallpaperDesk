#pragma once
#include "options.h"
#include "wayland.h"
#include <sys/types.h>

typedef struct {
    pid_t pid;
    int socket,index;
    unsigned long layer;
    unsigned plasma;
    WdLayer *wayland;
    uint64_t deadline,duration,position,release_at,started_at;
    size_t used;
    bool ready,failed,paused,stopped,frame,metadata,discard,closed,sleeping,restoring;
    bool worker,obscured,activated,audio,seeking,corrected;
    int gain;
    unsigned gain_command,opacity;
    bool can_blend;
    char line[4096];
} WdPlayer;

#define WD_IDLE_PLAYER ((WdPlayer){.index=-1,.socket=-1})
bool wd_player_open(WdPlayer *p,const WdOptions *o,int index,const WdPlayer *resume);
bool wd_player_suspend(WdPlayer *p,const WdOptions *o,bool hidden,uint64_t now);
void wd_player_update(WdPlayer *p,const WdOptions *o,uint64_t now);
void wd_player_activate(WdPlayer *p,const WdOptions *o);
void wd_player_pause(WdPlayer *p,bool pause);
void wd_player_close(WdPlayer *p);
void wd_player_reaped(WdPlayer *p,pid_t pid,int status);
bool wd_set_photo(WdBackend backend,const char *path,WdFit mode);
void wd_player_gain(WdPlayer *p,const WdOptions *options,unsigned weight);
bool wd_player_seek(WdPlayer *p,uint64_t position);
void wd_player_opacity(WdPlayer *p,unsigned weight);
