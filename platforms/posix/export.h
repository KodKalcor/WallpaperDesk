#pragma once
#include "upscale.h"
#include "compare.h"
#include <stdatomic.h>

typedef enum {
    WD_EXPORT_READY, WD_EXPORT_CANCELLED, WD_EXPORT_TOOLS, WD_EXPORT_MEDIA, WD_EXPORT_SIZE,
    WD_EXPORT_STORAGE, WD_EXPORT_EXISTS, WD_EXPORT_ENCODE, WD_EXPORT_CHANGED, WD_EXPORT_VALIDATE,
    WD_EXPORT_AUDIO, WD_EXPORT_FRAME, WD_EXPORT_FITS, WD_EXPORT_NO_SCREEN
} WdExportResult;

// Fixed options use WdScaleTarget values. The last menu item asks the
// export worker to choose a size after it has read the source metadata.
enum { WD_EXPORT_SCREEN=WD_SCALE_COUNT,WD_EXPORT_CHOICES };

static inline WdRect wd_export_pixels(double w,double h,double scale)
{
    double x=w*scale,y=h*scale;
    if (!(scale>0 && x>=1 && y>=1 && x<=65536 && y<=65536)) return (WdRect){};
    return (WdRect){0,0,(int)(x+0.5),(int)(y+0.5)};
}

typedef struct {
    const char *input,*destination; // optional explicit destination
    int target;
    WdRect screen;
    WdFit fit;
    WdDetail detail;
    atomic_bool cancel;
    atomic_int permille;
    int width,height;
    bool cached;
    char *path; // ownership passes to caller after a successful export
    // A non-null comparison requests one frame only. Its storage is owned
    // by the caller, remains valid through completion and is never cached.
    WdComparison *comparison;
    unsigned sample; // 0, 1, 2 = 15%, 50%, 85%
} WdExport;

static inline uint64_t wd_export_time(uint64_t ms,unsigned sample)
{
    unsigned percent=15+35*sample;
    return (ms/100)*percent+(ms%100)*percent/100;
}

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
