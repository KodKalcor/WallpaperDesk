// Run only under tools/test-x11.sh on a private Xvfb display. The simulated
// foreground client stays BELOW the desktop to exercise the EWMH path alone.
#include "x11.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr,"X11:%d: %s\n",__LINE__,#condition); return 1; } } while (0)

static bool visible(Display *x)
{
    XSync(x,False);
    bool covered=false,resized=false;
    return wd_x_events(&covered,&resized) && !covered && !resized;
}

static void set_window(Display *x,Window root,Atom key,Window id)
{
    XChangeProperty(x,root,key,XA_WINDOW,32,PropModeReplace,(unsigned char *)&id,1);
}

// Read one pixel of this test's private 24-bit Xvfb screen, including
// the second client's nested window (as used by embedded video sinks).
static bool colour(Display *x,Window root,int red,int green,int blue)
{
    unsigned long pixel=0;
    for (unsigned i=0;i<60;i++) {
        XImage *image=XGetImage(x,root,320,240,1,1,AllPlanes,ZPixmap);
        if (!image) return false;
        pixel=XGetPixel(image,0,0);
        XDestroyImage(image);
        if (abs((int)(pixel>>16&255)-red)<=1 && abs((int)(pixel>>8&255)-green)<=1 &&
            abs((int)(pixel&255)-blue)<=1) return true;
        nanosleep(&(struct timespec){.tv_nsec=5000000L},nullptr);
    }
    fprintf(stderr,"X11 expected rgb(%d,%d,%d), got %06lx\n",red,green,blue,pixel);
    return false;
}

int main(int argc,char **argv)
{
    CHECK(argc==2 && argv[1][0]==':' && getenv("DISPLAY") && !strcmp(argv[1],getenv("DISPLAY")));
    CHECK(wd_x_open(1,true)>=0);
    Display *x=XOpenDisplay(argv[1]);
    CHECK(x);
    Window root=DefaultRootWindow(x);
    Atom focus=XInternAtom(x,"_NET_ACTIVE_WINDOW",False);
    Atom state=XInternAtom(x,"_NET_WM_STATE",False);
    Atom full=XInternAtom(x,"_NET_WM_STATE_FULLSCREEN",False);
    Window client=XCreateSimpleWindow(x,root,0,0,640,480,0,0,0);
    XLowerWindow(x,client);
    XMapWindow(x,client);
    set_window(x,root,focus,client);
    CHECK(visible(x));
    XChangeProperty(x,client,state,XA_ATOM,32,PropModeReplace,(unsigned char *)&full,1);
    CHECK(!visible(x));
    XResizeWindow(x,client,320,480);
    CHECK(visible(x));
    XMoveResizeWindow(x,client,640,0,640,480);
    CHECK(visible(x));
    XMoveWindow(x,client,0,0);
    CHECK(!visible(x));
    XUnmapWindow(x,client);
    CHECK(visible(x));
    XMapWindow(x,client);
    CHECK(!visible(x));
    XDeleteProperty(x,client,state);
    CHECK(visible(x));
    XChangeProperty(x,client,state,XA_ATOM,32,PropModeReplace,(unsigned char *)&full,1);
    CHECK(!visible(x));
    // The active property can outlive the client briefly. Force stale-XID
    // queries and a focus change after the old subscription is gone.
    XDestroyWindow(x,client);
    CHECK(visible(x));
    set_window(x,root,focus,None);
    CHECK(visible(x));
    for (int i=0;i<64;i++) {
        client=XCreateSimpleWindow(x,root,0,0,640,480,0,0,0);
        set_window(x,root,focus,client);
        XDestroyWindow(x,client);
        CHECK(visible(x));
    }
    XDeleteProperty(x,root,focus);
    CHECK(visible(x));
    Window lower=wd_x_layer(),upper=wd_x_layer();
    CHECK(lower && upper);
    Window child=XCreateSimpleWindow(x,upper,0,0,640,480,0,0,0x0000ff);
    XMapWindow(x,child);
    XSetWindowBackground(x,lower,0xff0000);
    XClearWindow(x,lower);
    XSync(x,False);
    wd_x_raise(lower);
    CHECK(colour(x,root,255,0,0));
    if (wd_x_blend(lower,upper,WD_UNITY/4)) {
        CHECK(colour(x,root,191,0,64));
        CHECK(wd_x_blend(lower,upper,WD_UNITY/2));
        CHECK(colour(x,root,127,0,128));
        XSetWindowBackground(x,child,0x00ff00);
        XClearWindow(x,child);
        XSync(x,False);
        CHECK(wd_x_blend(lower,upper,3*WD_UNITY/4));
        CHECK(colour(x,root,64,191,0));
        puts("X11 server-side 25%, 50%, 75% and live nested surface OK");
    } else CHECK(!getenv("WD_REQUIRE_X_BLEND"));
    wd_x_raise(upper);
    CHECK(colour(x,root,0,255,0));
    wd_x_drop(lower);
    wd_x_drop(upper);
    XCloseDisplay(x);
    wd_x_close();
    puts("X11 fullscreen visibility, geometry and disappearing windows OK");
    return 0;
}
