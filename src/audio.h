#pragma once
#include "child.h"

typedef struct WdAudio WdAudio;

void wd_audio_update(WdAudio **audio,HANDLE file,WdChannel *shared,HANDLE status,
                     int64_t origin,bool playing);
void wd_audio_close(WdAudio *audio);
