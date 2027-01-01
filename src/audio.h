#pragma once
#include "child.h"

typedef struct WdAudio WdAudio;
typedef enum { WD_AUDIO_DROP, WD_AUDIO_PREPARE, WD_AUDIO_PLAY } WdAudioRoute;

void wd_audio_update(WdAudio **audio,HANDLE file,WdChannel *shared,HANDLE status,
                     int64_t origin,WdAudioRoute route);
void wd_audio_close(WdAudio *audio);
