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

// A single, normal-rate AAC presentation edit. All times are in decoded
// samples. The sample count and rate must also match the new file.
typedef struct {
    uint32_t rate,packets,skip,duration;
} WdMp4Edit;

typedef struct {
    uint64_t offset;
    unsigned char *data;
    uint32_t size;
} WdMp4Patch;

// Only for an unchanged AAC stream copied to a new MP4. Malformed files,
// edits involving multiple segments, different packet counts and unfamiliar
// layouts produce no patch. On success free(patch.data) after writing the
// replacement trailer. No change to mdat or sample offsets is needed.
WdMp4Edit wd_mp4_audio_edit(WdMp4Input source);
WdMp4Patch wd_mp4_restore_edit(WdMp4Input output,WdMp4Edit edit);
