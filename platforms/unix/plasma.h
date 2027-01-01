#pragma once
#include "options.h"

// Control a wallpaper surface explicitly selected in Plasma. Only the native
// controller reads the playlist, chooses a step and schedules its deadline.
int wd_plasma_open(const WdOptions *options);
void wd_plasma_close(void);
bool wd_plasma_pending(void);
bool wd_plasma_dispatch(void);
bool wd_plasma_hidden(void);
void wd_plasma_settings(void);
void wd_plasma_set(bool paused,bool manual,int gain);
unsigned wd_plasma_prepare(int index,uint64_t position);
void wd_plasma_clock(unsigned id,uint64_t position,uint64_t started);
void wd_plasma_seek(unsigned id,uint64_t position);
void wd_plasma_blend(unsigned from,unsigned to,unsigned weight);
bool wd_plasma_update(unsigned id,bool *ready,uint64_t *duration,uint64_t *deadline,uint64_t now);
void wd_plasma_activate(unsigned id);
void wd_plasma_drop(unsigned id);
