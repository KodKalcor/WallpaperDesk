#pragma once
#include "win.h"
#include <mfapi.h>
#include <mfidl.h>
#include <stdlib.h>

// Media Foundation timestamps are in 100 ns units. Some containers store
// only milliseconds (1024 samples at 48 kHz alternate between 21 and 22 ms).
// Keep the remainder when advancing, including at 44.1 kHz.
typedef struct {
    int64_t next;
    unsigned remainder;
    bool running;
} WdPcmClock;

static inline int64_t wd_pcm_packet(WdPcmClock *clock,IMFSample *sample,int64_t stamp,
                                    unsigned rate,unsigned frames)
{
    UINT32 gap=0;
    if (!clock->running || llabs(stamp-clock->next)>WD_MS_100NS ||
        (stamp!=clock->next &&
         SUCCEEDED(IMFSample_GetUINT32(sample,&MFSampleExtension_Discontinuity,&gap)) && gap)) {
        clock->running=true;
        clock->remainder=rate/2;
    } else stamp=clock->next;
    int64_t span=(int64_t)frames*WD_SECOND+clock->remainder;
    clock->next=stamp+span/rate;
    clock->remainder=(unsigned)(span%rate);
    return stamp;
}
