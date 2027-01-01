#pragma once
#include "win.h"
#include <mfobjects.h>

HRESULT wd_stream(HANDLE file,IMFByteStream **out,bool *matroska);
int64_t wd_stream_duration(HANDLE file,int64_t movie);
