#pragma once
#include <stddef.h>
#include <stdint.h>

// Random access only to small metadata fields. No media payload is mapped.
typedef struct {
    void *context;
    uint64_t length;
    bool (*read_at)(void *context,uint64_t offset,void *buffer,size_t bytes);
} WdMp4Input;

// A video track repeats on its own presentation boundary. AAC or another
// track can make the duration of the entire movie a little longer.
// Return the demuxer's duration if the track timing is ambiguous.
int64_t wd_mp4_video_time(WdMp4Input input,int64_t movie_100ns);
