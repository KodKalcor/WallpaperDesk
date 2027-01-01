// Compiled only into wd_clock_host. Inspect the GPU's own 640x360 surface
// before Present discards it. No desktop or other apps are captured.
#include "child.h"
#include "video.h"
#include "clock_gfx.h"

static LONG frame;

static int row(const WdImage *image,int band)
{
    const uint32_t *p=image->pixels+(90+band*180)*640+32;
    int bits=0;
    for (int i=0;i<10;i++) {
        unsigned gray=p[i*64]&255;
        if (gray>35 && gray<220) return -1;
        if (gray>127) bits|=1<<i;
    }
    if (!bits) return 0;
    if ((bits&513)!=512) return -1;
    return 1+((bits>>1)&255);
}

void wd_clock_capture(WdVideo *video,unsigned index)
{
    WdImage image={};
    frame=-1;
    if (SUCCEEDED(wd_video_capture(video,index,&image)) && image.w==640 && image.h==360) {
        int a=row(&image,0),b=row(&image,1);
        if (a>0 && !b) frame=a;
        if (b>0 && !a) frame=b+256;
    }
    wd_image_free(&image);
}

// Delay the first decoded candidate and two further reads. This emulates
// a slow seek followed by a busy decoder, without loading the system.
void wd_clock_slow_seek(WdTimings *metrics)
{
    if (!metrics) return;
    LONG delay=InterlockedExchange(&metrics->seek_stall_ms,0);
    if (delay>0 && delay<=3000) {
        Sleep((DWORD)delay);
        InterlockedExchange(&metrics->seek_stall_ms,-2);
    } else if (delay==-2 || delay==-1) {
        Sleep(55);
        InterlockedExchange(&metrics->seek_stall_ms,delay+1);
    }
}

void wd_clock_publish(WdTimings *metrics,bool opening)
{
    if (!metrics) return;
    uint64_t mark=(wd_clock_ms()<<16)|(uint16_t)frame;
    if (opening) InterlockedExchange64(&metrics->first_picture,(LONG64)mark);
    InterlockedExchange64(&metrics->picture,(LONG64)mark);
    // Block only the synthetic player, immediately after a measured swap.
    LONG delay=InterlockedExchange(&metrics->stall_ms,0);
    if (delay>0 && delay<=5000) {
        Sleep((DWORD)delay);
        InterlockedExchange(&metrics->stall_ms,-1);
    } else if (delay<0) InterlockedExchange64(&metrics->recovered_picture,(LONG64)mark);
}
