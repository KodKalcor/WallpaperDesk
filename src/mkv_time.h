#pragma once
#include <stddef.h>
#include <stdint.h>

// Check only the bounded prefix of an ordinary finite Matroska/WebM file.
// Return the demuxer's presentation duration unless an unambiguous video
// DURATION tag identifies a nearby, shorter boundary.
enum { WD_MKV_PREFIX=16384 };
int64_t wd_mkv_video_time(const unsigned char *data,size_t bytes,uint64_t file_size,int64_t movie_100ns);
