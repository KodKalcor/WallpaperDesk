#include "render.h"
#include "gnome.h"
#include "gstreamer.h"
#include "wayland.h"
#include "x11.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

enum { CONTROL=3 };

static bool report(char event,uint64_t value)
{
    char line[32];
    int n=snprintf(line,sizeof(line),"%c %llu\n",event,(unsigned long long)value);
    int sent=0;
    while (sent<n) {
        ssize_t result=send(CONTROL,line+sent,(size_t)(n-sent),0);
        if (result<0 && errno==EINTR) continue;
        if (result<=0) return false;
        sent+=(int)result;
    }
    return true;
}

static bool control(WdLayer *wayland,WdGst *gst,const unsigned char bytes[WD_RENDER_BYTES],bool *ready)
{
    unsigned command=bytes[0],level=bytes[1],gain=(unsigned)bytes[2]<<8|bytes[3];
    if ((command&0xf0)==WD_RENDER_SEEK) {
        uint64_t ms=wd_unpack_seek(bytes);
        if (!*ready || ms==UINT64_MAX ||
            !(wayland ? wd_layer_seek(wayland,ms) : wd_gst_seek(gst,ms))) return false;
        *ready=false;
        return true;
    }
    if (command==WD_RENDER_OPACITY) return wd_layer_opacity(wayland,gain);
    if (command==WD_RENDER_GAIN && level<=100) {
        if (wayland) wd_layer_volume(wayland,level,gain);
        else wd_gst_volume(gst,level,gain);
        return true;
    }
    if (command!=WD_RENDER_PLAY && command!=WD_RENDER_PAUSE) return false;
    bool paused=command==WD_RENDER_PAUSE;
    if (wayland) wd_layer_pause(wayland,paused);
    else if (!wd_gst_pause(gst,paused)) return false;
    return !paused || report('P',wayland ? wd_layer_position(wayland) : wd_gst_position(gst));
}

static int render(int shell,WdLayer *w,WdGst *gst)
{
    bool ready=false,hidden=false;
    unsigned char message[WD_RENDER_BYTES];
    unsigned used=0;
    uint64_t duration=0;
    for (;;) {
        bool started=ready;
        if (w && !wd_layer_update(w,&ready,&duration)) return 1;
        if (gst && !wd_gst_update(gst,&ready,&duration)) return 1;
        if (ready && !started) {
            // A prepared surface stays silent and transparent until its cue.
            if (w) wd_layer_pause(w,true);
            if (wd_layer_can_blend(w) && !report('A',1)) return 1;
            if (!report('R',duration)) return 1;
        }
        bool covered=w && wd_layer_hidden(w,wd_now_ms());
        if (covered!=hidden) {
            hidden=covered;
            if (!report('H',hidden)) return 1;
        }
        struct pollfd work[]={{CONTROL,POLLIN,0},{shell,POLLIN,0},
                              {wd_layer_fd(w),POLLIN,0},{wd_layer_movie_fd(w),POLLIN,0},
                              {gst ? wd_gst_fd(gst) : -1,POLLIN,0}};
        int n=poll(work,sizeof(work)/sizeof(*work),-1);
        if (n<0 && errno==EINTR) continue;
        if (n<0) return 1;
        if (work[0].revents) {
            unsigned char commands[128];
            ssize_t count=recv(CONTROL,commands,sizeof(commands),0);
            if (count==0) return 0;
            if (count<0 && errno!=EINTR) return 1;
            for (ssize_t i=0;i<count;i++) {
                message[used++]=commands[i];
                if (used==sizeof(message)) {
                    if (!control(w,gst,message,&ready)) return 1;
                    used=0;
                }
            }
        }
        for (size_t i=1;i<sizeof(work)/sizeof(*work);i++)
            if (work[i].revents&(POLLHUP|POLLNVAL|POLLERR)) return 1;
        if (work[1].revents && !wd_shell_dispatch()) return 1;
    }
}

static int start(const WdOptions *o,unsigned long layer,uint64_t start_ms)
{
    WdLayer *w=nullptr;
    WdGst *gst=nullptr;
    int shell=-1;
    if (o->backend==WD_X11 && layer) {
        if (wd_x_connect_layer(layer)) gst=wd_gst_open(o,0,layer,start_ms);
        if (!gst) fputs("X11 video needs mpv or GStreamer with playbin and ximagesink.\n",stderr);
    } else if (!layer && (o->backend==WD_WAYLAND || o->backend==WD_SHELL)) {
        if (o->backend==WD_SHELL && (shell=wd_shell_open(o->output))<0) return 1;
        w=wd_layer_video(o,0,start_ms);
        if (!w) fputs("Check the Wayland protocol, output name and media libraries.\n",stderr);
    } else return 2;
    int rc=w || gst ? render(shell,w,gst) : 1;
    wd_gst_close(gst);
    wd_layer_close(w);
    wd_shell_close();
    wd_x_close();
    return rc;
}

// Only accept a connected local socket inherited from the controller.
bool wd_local_channel(int kind)
{
    struct sockaddr_storage peer={};
    int type;
    socklen_t len=sizeof(type),size=sizeof(peer);
    if (getsockopt(CONTROL,SOL_SOCKET,SO_TYPE,&type,&len) || type!=kind ||
        getpeername(CONTROL,(struct sockaddr *)&peer,&size)) return false;
    if (peer.ss_family!=AF_UNIX) return false;
    return fcntl(CONTROL,F_SETFD,FD_CLOEXEC)>=0;
}

// The process is also the lifetime boundary for driver allocations, decoder
// threads and dlopen dependencies which a library may keep after teardown.
int wd_render_main(int argc,char **argv)
{
    if (argc<6 || !wd_local_channel(SOCK_STREAM) || signal(SIGPIPE,SIG_IGN)==SIG_ERR) return 2;
    int ms=wd_decimal(argv[3],86400000);
    char *end;
    errno=0;
    unsigned long layer=strtoul(argv[2],&end,10);
    if (ms<0 || errno || argv[2]==end || *end || layer>UINT32_MAX) return 2;
    WdOptions o;
    int rc=2;
    if (!wd_options_parse(&o,argc-3,argv+3) && !o.check && o.plan.deck.count==1 && o.video[0])
        rc=start(&o,layer,(uint64_t)ms);
    wd_plan_release(&o.plan);
    close(CONTROL);
    return rc;
}
