#pragma once
#include "win.h"
#include <mfobjects.h>

HRESULT wd_stream(HANDLE file,IMFByteStream **out,bool *matroska);
