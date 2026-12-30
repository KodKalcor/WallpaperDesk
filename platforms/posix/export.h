#pragma once
#include "upscale.h"
#include <stdatomic.h>

typedef enum {
    WD_EXPORT_READY, WD_EXPORT_CANCELLED, WD_EXPORT_TOOLS, WD_EXPORT_MEDIA, WD_EXPORT_SIZE,
    WD_EXPORT_STORAGE, WD_EXPORT_EXISTS, WD_EXPORT_ENCODE, WD_EXPORT_CHANGED, WD_EXPORT_VALIDATE,
    WD_EXPORT_AUDIO
} WdExportResult;

typedef struct {
    const char *input,*destination; // optional explicit destination
    WdScaleTarget target;
    WdDetail detail;
    atomic_bool cancel;
    atomic_int permille;
    int width,height;
    bool cached;
    char *path; // ownership passes to caller after a successful run
} WdExport;

typedef struct {
    int w,h,turn;
    uint64_t ms;
    bool video,audio,aac,h264,hdr,anamorphic,native;
} WdMovie;

#ifdef __APPLE__
bool wd_av_probe(const char *file,WdMovie *movie);
bool wd_av_encode(WdExport *job,const WdMovie *before,const char *input,const char *output);
#endif

#ifndef WD_IOS
uint64_t wd_local_duration(const char *file,const atomic_bool *cancel);
int wd_export_cli(int argc,char **argv);
#endif
WdExportResult wd_export(WdExport *job);
const char *wd_export_message(WdExportResult result);
