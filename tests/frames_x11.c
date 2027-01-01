// Only tools/test-clock.sh sets up this isolated 320x180 Xvfb display.
// Compare two frame numbers and their relative opacity with one monotonic
// clock spanning all the real cover events, including decoder restarts.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int64_t now(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC,&time);
    return time.tv_sec*1000LL+time.tv_nsec/1000000;
}

static void wait_until(int64_t when)
{
    struct timespec delay={.tv_sec=(time_t)(when/1000),.tv_nsec=(long)(when%1000)*1000000};
    clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&delay,nullptr);
}

typedef struct {
    int a,b,first,second;
} Samples;
static bool short_loop;

static int decode(XImage *frame,int y,int *level)
{
    int black=(int)(XGetPixel(frame,16,y)&255);
    int white=(int)(XGetPixel(frame,304,y)&255);
    *level=white-black;
    if (*level<20) return -1;
    int bits=0;
    for (int bit=0;bit<8;bit++)
        if ((int)(XGetPixel(frame,48+32*bit,y)&255)>(white+black)/2) bits|=1<<bit;
    return bits*40;
}

static Samples sample(Display *x,Window root)
{
    XImage *frame=XGetImage(x,root,0,0,320,180,AllPlanes,ZPixmap);
    Samples s={.a=-1,.b=-1};
    if (frame) {
        s.a=decode(frame,45,&s.first);
        s.b=decode(frame,135,&s.second);
        XDestroyImage(frame);
    }
    return s;
}

static bool matches(Samples s,int ms)
{
    int fade=short_loop ? 4000 : 2000,step=10000-fade;
    int a=ms%(step*2),b=(ms+step)%(step*2);
    int level=ms<step ? 0 : a<fade ? 255*(fade-a)/fade : a<step ? 0 :
              a<10000 ? 255*(a-step)/fade : 255;
    if (abs(s.first+s.second-255)>32 || abs(s.second-level)>29) return false;
    if (level<220 && (s.a<0 || abs(s.a-a)>180)) return false;
    if (level>35) {
        int error=abs(s.b-b);
        if (short_loop) {
            if (s.b>=1000) return false;
            error%=1000;
            if (error>500) error=1000-error;
        }
        if (s.b<0 || error>180) return false;
    }
    return true;
}

static bool uncover(Display *x,Window root,Window cover,int64_t start,int hide,int show,int interrupt)
{
    if (now()>start+hide) return false;
    wait_until(start+hide);
    XMapRaised(x,cover);
    XSync(x,False);
    if (interrupt) {
        // Briefly expose the desktop just before the outgoing movie ends.
        // Its successor can still be opening when another window covers it.
        wait_until(start+interrupt);
        XUnmapWindow(x,cover);
        XSync(x,False);
        wait_until(start+interrupt+12);
        XMapRaised(x,cover);
        XSync(x,False);
    }
    wait_until(start+show);
    XUnmapWindow(x,cover);
    XSync(x,False);
    int samples=0;
    while (true) {
        Samples s=sample(x,root);
        int ms=(int)(now()-start);
        bool match=matches(s,ms);
        if (match || ms>show+1400 || samples) {
            printf("reveal at %d ms + %d ms, rows %d / %d ms, levels %d / %d\n",
                   show,ms-show,s.a,s.b,s.first,s.second);
            fflush(stdout);
            if (!match) return false;
            if (++samples==2) return true;
        }
        wait_until(now()+(samples ? 120 : 12));
    }
}

int main(void)
{
    const char *display=getenv("WD_TEST_XVFB");
    if (!display || !getenv("DISPLAY") || strcmp(display,getenv("DISPLAY"))) return 2;
    Display *x=XOpenDisplay(display);
    if (!x || DisplayWidth(x,0)!=320 || DisplayHeight(x,0)!=180 || DefaultDepth(x,0)!=24)
        return 2;
    Window root=DefaultRootWindow(x);
    Window cover=XCreateSimpleWindow(x,root,0,0,320,180,0,0,0x446666);
    int64_t deadline=now()+18000,start=0;
    int64_t first=0;
    while (now()<deadline) {
        Samples s=sample(x,root);
        if (!first && s.a>=0 && s.first>220 && s.b<0) first=now()-s.a;
        if (s.a>=160 && s.a<630 && s.first>220 && s.b<0) {
            // The very first visible frame is our only time origin. A
            // stalled frame during cold startup must not reset that clock.
            int64_t rolling=now()-s.a;
            start=first;
            printf("initial visible frame at %lld ms, rolling at %lld ms, delta %lld ms\n",
                   (long long)first,(long long)rolling,(long long)(rolling-first));
            break;
        }
        wait_until(now()+8);
    }
    // Short hold, a released pair inside the blend, a new single scene,
    // an overlap which expires while the players are opening and more
    // than one entire cycle with neither player resident.
    short_loop=getenv("WD_CLOCK_LOOPS")!=nullptr;
    bool ok=start && uncover(x,root,cover,start,800,1540,0);
    if (short_loop) {
        ok=ok && uncover(x,root,cover,start,3000,8350,0) &&
           uncover(x,root,cover,start,10250,14320,0) &&
           uncover(x,root,cover,start,16300,20400,0);
    } else {
        ok=ok && uncover(x,root,cover,start,3200,8300,0) &&
           uncover(x,root,cover,start,10600,13400,0) &&
           uncover(x,root,cover,start,15100,17980,0) &&
           uncover(x,root,cover,start,19900,40700,0);
    }
    if (ok && !short_loop && getenv("WD_CLOCK_INTERRUPTS")) {
        ok=uncover(x,root,cover,start,43000,50020,49972) &&
           uncover(x,root,cover,start,52300,57974,0) &&
           uncover(x,root,cover,start,60400,65972,65700) &&
           uncover(x,root,cover,start,68000,72760,72400);
    }
    XDestroyWindow(x,cover);
    XCloseDisplay(x);
    if (!ok) fputs("Unexpected timeline on the private Xvfb screen\n",stderr);
    return ok ? 0 : 1;
}
