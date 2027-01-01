#pragma once
#include "win.h"
#include "mp4_time.h"
#include <mfobjects.h>

HRESULT wd_stream(HANDLE file,IMFByteStream **out,bool *matroska);
int64_t wd_stream_duration(HANDLE file,int64_t movie,bool matroska);
WdMp4Edit wd_stream_audio_edit(HANDLE file);
