// Optional, single-thread filter measurement. No decoder, encoder, I/O or
// process startup is included in the timed interval. No media file is needed.
#include "upscale.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

static double now(void)
{
#ifdef _WIN32
    LARGE_INTEGER at,frequency;
    QueryPerformanceCounter(&at);
    QueryPerformanceFrequency(&frequency);
    return 1000.0*(double)at.QuadPart/frequency.QuadPart;
#else
    struct timespec t;
    timespec_get(&t,TIME_UTC);
    return t.tv_sec*1000.0+t.tv_nsec/1000000.0;
#endif
}

static int order(const void *a,const void *b)
{
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}

static bool measure(int w,int h,int width,int height,WdDetail detail)
{
    enum { ROUNDS=25 };
    size_t stride=w+16,capacity=(size_t)width*height*3/2;
    uint8_t *input=malloc(stride*h*3/2),*out=malloc(capacity);
    WdUpscale *p=wd_upscale_new(w,h,width,height,detail);
    if (!input || !out || !p) return false;
    uint32_t random=0x5b4aa9d1;
    for (size_t i=0;i<stride*h*3/2;i++) {
        random=random*1664525u+1013904223u;
        input[i]=(uint8_t)(random>>24);
    }
    double timings[ROUNDS];
    for (int i=-3;i<ROUNDS;i++) {
        input[(i+3)*17]++;
        double start=now();
        if (!wd_upscale_nv12(p,input,input+stride*h,stride,out,capacity)) return false;
        if (i>=0) timings[i]=now()-start;
    }
    uint64_t check=0;
    for (size_t i=0;i<capacity;i++) check=check*257+out[i];
    qsort(timings,ROUNDS,sizeof(double),order);
    printf("%dx%d -> %dx%d  mode %d  p50 %.3f ms  p95 %.3f ms  %016llx  %s\n",
           w,h,width,height,(int)detail,timings[ROUNDS/2],timings[23],(unsigned long long)check,
           wd_upscale_uses_avx2(p) ? "avx2" : "baseline");
    fflush(stdout);
    wd_upscale_free(p);
    free(input);
    free(out);
    return true;
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    return measure(320,180,640,360,WD_DETAIL_BALANCED) &&
           measure(640,360,1280,720,WD_DETAIL_BALANCED) &&
           measure(480,270,1920,1080,WD_DETAIL_BALANCED) &&
           measure(640,360,1920,1080,WD_DETAIL_BALANCED) &&
           measure(1280,720,1920,1080,WD_DETAIL_BALANCED) &&
           measure(1920,1080,2560,1440,WD_DETAIL_BALANCED) &&
           measure(960,540,3840,2160,WD_DETAIL_BALANCED) &&
           measure(720,480,1620,1080,WD_DETAIL_SOFT) &&
           measure(1080,1920,2160,3840,WD_DETAIL_SHARP) &&
           measure(1920,1080,3840,2160,WD_DETAIL_BALANCED) ? 0 : 1;
}
