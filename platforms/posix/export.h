#pragma once
#include "upscale.h"
#include <stdatomic.h>

typedef enum {
    WD_EXPORT_READY, WD_EXPORT_CANCELLED, WD_EXPORT_TOOLS, WD_EXPORT_MEDIA, WD_EXPORT_SIZE,
    WD_EXPORT_STORAGE, WD_EXPORT_EXISTS, WD_EXPORT_ENCODE, WD_EXPORT_CHANGED, WD_EXPORT_VALIDATE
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

uint64_t wd_local_duration(const char *file,const atomic_bool *cancel);
WdExportResult wd_export(WdExport *job);
const char *wd_export_message(WdExportResult result);
int wd_export_cli(int argc,char **argv);
