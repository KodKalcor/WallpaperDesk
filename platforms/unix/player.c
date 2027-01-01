#include "player.h"
#include "render.h"
#include "gnome.h"
#include "plasma.h"
#include "x11.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

// Pass an argument vector directly. Paths never enter a command interpreter.
// A private inherited socket is the only control channel to a video player.
static pid_t launch(char *const args[],int channel,bool optional)
{
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions)) return -1;
    pid_t pid=-1;
    int e=posix_spawn_file_actions_addopen(&actions,STDIN_FILENO,"/dev/null",O_RDONLY,0);
    if (!e && channel>=0) e=posix_spawn_file_actions_adddup2(&actions,channel,3);
    if (!e) e=posix_spawnp(&pid,args[0],&actions,nullptr,args,environ);
    posix_spawn_file_actions_destroy(&actions);
    if (e) {
        if (!optional || e!=ENOENT) fprintf(stderr,"%s: %s\n",args[0],strerror(e));
        return -1;
    }
    return pid;
}

static bool run(char *const args[])
{
    pid_t pid=launch(args,-1,false);
    if (pid<0) return false;
    int status;
    pid_t result;
    do result=waitpid(pid,&status,0); while (result<0 && errno==EINTR);
    return result==pid && WIFEXITED(status) && WEXITSTATUS(status)==0;
}

static bool setting(char *schema,char *key,char *value)
{
    char *args[]={"gsettings","set",schema,key,value,nullptr};
    return run(args);
}

// MATE expects a local filename, not a percent-encoded URI. Quote it for
// GVariant so that a backslash in a real filename survives parsing.
static bool mate_photo(const char *path,char *mode)
{
    char *value=malloc(2*strlen(path)+3);
    if (!value) return false;
    char *q=value;
    *q++='\'';
    for (const char *s=path;*s;s++) {
        if (*s=='\\' || *s=='\'') *q++='\\';
        *q++=*s;
    }
    *q++='\'';
    *q=0;
    bool ok=setting("org.mate.background","picture-filename",value) &&
            setting("org.mate.background","picture-options",mode);
    free(value);
    return ok;
}

bool wd_set_photo(WdBackend backend,const char *path,WdFit mode)
{
    if (backend==WD_KDE) {
        static char *const modes[]={"preserveAspectCrop","preserveAspectFit","stretch","pad"};
        char *args[]={"plasma-apply-wallpaperimage","--fill-mode",modes[mode],(char *)path,nullptr};
        return run(args);
    }
    static char *const modes[]={"zoom","scaled","stretched","centered"};
    if (backend==WD_MATE) return mate_photo(path,modes[mode]);
    if (backend!=WD_GNOME) return false;
    char *schema="org.gnome.desktop.background";
    char *uri=malloc(strlen(path)*3+8);
    if (!uri) return false;
    strcpy(uri,"file://");
    char *tail=uri+7;
    for (const unsigned char *p=(const unsigned char *)path;*p;p++) {
        if (isalnum(*p) || strchr("/_.~-",*p)) *tail++=(char)*p;
        else { snprintf(tail,4,"%%%02X",*p); tail+=3; }
    }
    *tail=0;
    bool ok=setting(schema,"picture-uri",uri);
    if (ok) {
        setting(schema,"picture-uri-dark",uri);
        ok=setting(schema,"picture-options",modes[mode]);
    }
    free(uri);
    return ok;
}

static bool send_bytes(WdPlayer *p,const void *text,size_t n)
{
    if (p->socket<0) return false;
    ssize_t sent;
    do sent=send(p->socket,text,n,0); while (sent<0 && errno==EINTR);
    if (sent<0 || (size_t)sent!=n) {
        p->failed=true;
        return false;
    }
    return true;
}

static bool command(WdPlayer *p,const char *text)
{
    return send_bytes(p,text,strlen(text));
}

static bool connect_player(WdPlayer *p,char *const args[],bool optional)
{
    int pair[2];
    if (socketpair(AF_UNIX,SOCK_STREAM,0,pair)) return false;
    p->socket=pair[0];
    if (fcntl(pair[0],F_SETFD,FD_CLOEXEC)<0 || fcntl(pair[1],F_SETFD,FD_CLOEXEC)<0 ||
        fcntl(pair[0],F_SETFL,O_NONBLOCK)<0) {
        close(pair[1]);
        return false;
    }
    p->pid=launch(args,pair[1],optional);
    close(pair[1]);
    if (p->pid<=0) return false;
    p->deadline=wd_now_ms()+20000;
    return true;
}

static bool video(WdPlayer *p,const WdOptions *o,const char *path,WdFit fit,bool fallback)
{
    static char *const scale[]={"--panscan=1","--keepaspect=yes","--keepaspect=no","--video-unscaled=yes"};
    char hwdec[60],wid[60],start[48];
    snprintf(hwdec,sizeof(hwdec),"--hwdec=%s",o->hwdec);
    snprintf(wid,sizeof(wid),"--wid=%lu",p->layer);
    char *args[40];
    int n=0;
    args[n++]="mpv";
    args[n++]="--config=no";
    args[n++]="--term-status-msg=";
    args[n++]="--load-scripts=no";
    args[n++]="--ytdl=no";
    args[n++]="--access-references=no";
    args[n++]="--sub-auto=no";
    args[n++]="--audio-file-auto=no";
    args[n++]="--input-default-bindings=no";
    args[n++]="--input-vo-keyboard=no";
    args[n++]="--input-terminal=no";
    args[n++]="--osc=no";
    args[n++]="--pause=yes";
    args[n++]="--osd-level=0";
    args[n++]="--audio-display=no";
    args[n++]="--loop-file=inf";
    args[n++]="--image-display-duration=inf";
    args[n++]="--input-ipc-client=fd://3";
    args[n++]="--cache=no";
    args[n++]="--demuxer-max-bytes=8MiB";
    args[n++]="--demuxer-max-back-bytes=1MiB";
    args[n++]="--vd-lavc-threads=2";
    if (p->position) {
        snprintf(start,sizeof(start),"--start=%llu.%03u",(unsigned long long)(p->position/1000),
                 (unsigned)(p->position%1000));
        args[n++]=start;
    }
    args[n++]=o->volume && o->video[p->index] ? "--volume=0" : "--audio=no";
    args[n++]=hwdec;
    args[n++]=scale[fit];
    args[n++]=o->verbose ? "--msg-level=all=warn" : "--msg-level=all=error";
    args[n++]="--title=WallpaperDesk";
    if (p->layer) args[n++]=wid;
    if (o->software) args[n++]="--vo=x11";
    args[n++]="--";
    args[n++]=(char *)path;
    args[n]=nullptr;
    if (!connect_player(p,args,fallback && !o->verbose)) return false;
    return command(p,"{\"command\":[\"observe_property\",1,\"pause\"]}\n");
}

static bool worker(WdPlayer *p,const WdOptions *o)
{
    char xid[24],position[24],gain[16];
    snprintf(xid,sizeof(xid),"%lu",p->layer);
    snprintf(position,sizeof(position),"%llu",(unsigned long long)p->position);
    snprintf(gain,sizeof(gain),"%d",o->volume);
    char *args[22]={(char *)o->executable,"--render",xid,position,
                    "--backend",(char *)wd_backend_name(o->backend),"--output",(char *)o->output,
                    "--hwdec",(char *)o->hwdec,"--fit",(char *)wd_fit_text(o->plan.deck.steps[p->index].fit),
                    "--volume",gain};
    int n=14;
    if (o->software) args[n++]="--software";
    if (o->verbose) args[n++]="--verbose";
    args[n++]="--";
    args[n++]=o->plan.paths[p->index];
    args[n]=nullptr;
    p->worker=true;
    p->paused=true;
    return connect_player(p,args,false);
}

static void send_control(WdPlayer *p,unsigned code,unsigned level,unsigned value)
{
    unsigned char bytes[WD_RENDER_BYTES]={(unsigned char)code,(unsigned char)level,
                                         (unsigned char)(value>>8),(unsigned char)value};
    send_bytes(p,bytes,sizeof(bytes));
}

bool wd_player_open(WdPlayer *p,const WdOptions *o,int index,const WdPlayer *resume)
{
    *p=WD_IDLE_PLAYER;
    p->index=index;
    p->gain=-1;
    p->paused=true;
    p->audio=o->volume && o->video[index];
    if (resume) {
        p->position=resume->position;
        p->restoring=true;
    }
    const char *path=o->plan.paths[index];
    if (!path) return false;
    WdFit fit=o->plan.deck.steps[index].fit;
    if (o->backend==WD_PLASMA) {
        p->deadline=UINT64_MAX;
        p->plasma=wd_plasma_prepare(index,p->position);
        p->can_blend=true;
        return p->plasma!=0;
    }
    if (wd_photo_backend(o->backend)) {
        if (o->video[index] || !wd_set_photo(o->backend,path,fit)) return false;
        p->ready=true;
        return true;
    }
    if (o->backend==WD_X11) {
        p->layer=wd_x_layer();
        if (!p->layer) return false;
        if (!o->video[index] && wd_x_photo(p->layer,path,fit)) {
            p->ready=true;
            return true;
        }
        if (o->video[index] && o->player==WD_PLAYER_GST) return worker(p,o);
    }
    if (o->backend==WD_WAYLAND || o->backend==WD_SHELL) {
        if (o->video[index]) return worker(p,o);
        p->wayland=wd_layer_photo(o->output,path,fit);
        p->ready=p->wayland!=nullptr;
        p->can_blend=wd_layer_can_blend(p->wayland);
        p->deadline=wd_now_ms()+20000;
        if (!p->wayland) fputs("Check the Wayland protocol, output name and media libraries.\n",stderr);
        return p->wayland!=nullptr;
    }
    bool fallback=p->layer && o->player==WD_PLAYER_AUTO && o->video[index] &&
                  (!strncmp(o->hwdec,"auto",4) || !strcmp(o->hwdec,"no"));
    if (video(p,o,path,fit,fallback)) return true;
    if (fallback && p->pid<0) {
        if (p->socket>=0) close(p->socket);
        p->socket=-1;
        p->pid=0;
        return worker(p,o);
    }
    return false;
}

// Only numeric replies and fixed event/property names are consumed.
static const char *field(const char *text,const char *key)
{
    const char *p=strstr(text,key);
    if (!p) return "";
    p+=strlen(key);
    p+=strspn(p," \t");
    if (*p!=':') return "";
    ++p;
    return p+strspn(p," \t");
}

static void event(WdPlayer *p)
{
    if (p->worker) {
        int value=p->used>=3 && p->line[1]==' ' ? wd_decimal(p->line+2,86400000) : -1;
        if (value<0) p->failed=true;
        else if (p->line[0]=='R' && !p->ready) {
            p->duration=(uint64_t)value;
            p->ready=true;
            p->seeking=false;
        } else if (p->line[0]=='A' && value==1 && !p->ready) p->can_blend=true;
        else if (p->line[0]=='P') {
            if (p->paused && !p->seeking) p->position=(uint64_t)value;
        }
        else if (p->line[0]=='H' && value<=1) p->obscured=value!=0;
        else p->failed=true;
        return;
    }
    const char *type=field(p->line,"\"event\"");
    if (!strncmp(type,"\"file-loaded\"",13))
        command(p,"{\"command\":[\"get_property\",\"duration\"],\"request_id\":7}\n");
    if (!strncmp(type,"\"playback-restart\"",18)) p->frame=true;
    if (!strncmp(type,"\"shutdown\"",10)) p->failed=true;
    if (!strncmp(type,"\"end-file\"",10)) {
        const char *reason=field(p->line,"\"reason\"");
        if (!strncmp(reason,"\"error\"",7)) p->failed=true;
    }
    const char *data=field(p->line,"\"data\"");
    if (!strncmp(type,"\"property-change\"",17) &&
        !strncmp(field(p->line,"\"name\""),"\"pause\"",7))
        p->stopped=!strncmp(data,"true",4);
    unsigned long id=strtoul(field(p->line,"\"request_id\""),nullptr,10);
    if (id==7) {
        double seconds=strtod(data,nullptr);
        if (seconds>0 && seconds<=86400) p->duration=(uint64_t)(1000.0*seconds+0.5);
        p->metadata=true;
    } else if (id==8 && p->paused && !p->seeking) {
        double seconds=strtod(data,nullptr);
        p->position=seconds>0 && seconds<=86400 ? (uint64_t)(1000.0*seconds+0.5) : 0;
    }
    p->ready=p->frame && p->metadata;
    if (p->ready) p->seeking=false;
}

void wd_player_update(WdPlayer *p,const WdOptions *o,uint64_t now)
{
    if (p->index<0 || p->failed) return;
    if (p->plasma && !wd_plasma_update(p->plasma,&p->ready,&p->duration,&p->deadline,now))
        p->failed=true;
    if (p->wayland && !wd_layer_update(p->wayland,&p->ready,&p->duration)) p->failed=true;
    if (p->socket>=0) {
        char bytes[4096];
        for (;;) {
            ssize_t n=recv(p->socket,bytes,sizeof(bytes),0);
            if (n<0 && errno==EINTR) continue;
            if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) break;
            if (n<=0) {
                if (o->backend==WD_PREVIEW && p->ready) p->closed=true;
                else p->failed=true;
                break;
            }
            for (ssize_t i=0;i<n;i++) {
                if (bytes[i]=='\n') {
                    p->line[p->used]=0;
                    if (!p->discard) event(p);
                    p->used=0;
                    p->discard=false;
                } else if (p->used+1<sizeof(p->line)) p->line[p->used++]=bytes[i];
                else p->discard=true;
            }
        }
    }
    if (!p->ready && now>=p->deadline) p->failed=true;
}

void wd_player_opacity(WdPlayer *p,unsigned weight)
{
    if (!p->can_blend || !p->ready || p->sleeping || p->plasma) return;
    unsigned value=wd_pack_weight(weight);
    if (p->opacity==value) return;
    if (p->worker) send_control(p,WD_RENDER_OPACITY,0,value);
    else if (!wd_layer_opacity(p->wayland,value)) p->failed=true;
    p->opacity=value;
}

void wd_player_activate(WdPlayer *p,const WdOptions *o)
{
    (void)o;
    if (p->plasma) wd_plasma_activate(p->plasma);
    if (p->layer) wd_x_raise(p->layer);
    wd_player_opacity(p,WD_UNITY);
    p->activated=true;
}

// Keep the decoder and desktop surface on short covers. Only resume after
// the renderer acknowledges a new frame at the requested position.
bool wd_player_seek(WdPlayer *p,uint64_t position)
{
    if (p->socket<0 || !p->ready || !p->paused || p->sleeping || position>=WD_DAY) return false;
    if (p->worker) {
        unsigned char bytes[WD_RENDER_BYTES];
        if (!wd_pack_seek(bytes,position) || !send_bytes(p,bytes,sizeof(bytes))) return false;
    } else {
        if (!p->layer) return false;
        char data[160];
        snprintf(data,sizeof(data),"{\"command\":[\"seek\",%llu.%03u,\"absolute+exact\"],\"request_id\":9}\n",
                 (unsigned long long)(position/1000),(unsigned)(position%1000));
        if (!command(p,data)) return false;
    }
    p->position=position;
    p->ready=p->frame=p->activated=false;
    p->restoring=p->seeking=true;
    p->deadline=wd_now_ms()+15000;
    return true;
}

void wd_player_pause(WdPlayer *p,bool pause)
{
    if (p->index<0 || p->paused==pause) return;
    uint64_t now=wd_now_ms();
    if (pause && p->started_at && now>=p->started_at && p->duration)
        p->position=wd_media_after(p->position,now-p->started_at,p->duration);
    p->started_at=pause ? 0 : now;
    p->paused=pause;
    if (p->plasma) wd_plasma_clock(p->plasma,p->position,p->started_at);
    if (p->socket<0) return;
    if (p->worker) {
        send_control(p,pause ? WD_RENDER_PAUSE : WD_RENDER_PLAY,0,0);
        return;
    }
    command(p,pause ? "{\"command\":[\"set_property\",\"pause\",true]}\n"
                   : "{\"command\":[\"set_property\",\"pause\",false]}\n");
    // Sample the position once per pause, never during the frame loop.
    if (pause && p->layer) {
        command(p,"{\"command\":[\"get_property\",\"time-pos\"],\"request_id\":8}\n");
    }
}

void wd_player_reaped(WdPlayer *p,pid_t pid,int status)
{
    if (p->pid!=pid || pid<=0) return;
    p->pid=0;
    if (WIFEXITED(status) && !WEXITSTATUS(status) && p->ready) p->closed=true;
    else p->failed=true;
}

static void release_decoder(WdPlayer *p)
{
    if (p->pid>0) {
        if (p->worker && p->socket>=0) shutdown(p->socket,SHUT_WR);
        else kill(p->pid,SIGTERM);
        // Keep X resources until the media process has released the drawable.
        for (int i=0;;i++) {
            int rc=waitpid(p->pid,nullptr,WNOHANG);
            if (rc>0 || (rc<0 && errno==ECHILD)) break;
            if (i>=60) {
                kill(p->pid,SIGKILL);
                while (waitpid(p->pid,nullptr,0)<0 && errno==EINTR) {}
                break;
            }
            nanosleep(&(struct timespec){.tv_nsec=5000000L},nullptr);
        }
    }
    if (p->socket>=0) close(p->socket);
    p->socket=-1;
    p->pid=0;
    p->worker=false;
    p->obscured=false;
}

bool wd_player_suspend(WdPlayer *p,const WdOptions *o,bool hidden,uint64_t now)
{
    if (!hidden || !o->unload_seconds || p->sleeping || !p->ready || p->index<0 ||
        !o->video[p->index] || (!p->layer && !p->worker)) {
        p->release_at=0;
        return false;
    }
    if (!p->release_at) p->release_at=now+(uint64_t)o->unload_seconds*1000;
    if (now<p->release_at) return false;
    // X11 and GNOME lock/fullscreen have independent visibility events.
    // Other Wayland compositors need a mapped surface for the wake callback.
    if (!p->layer && !wd_shell_paused(o->auto_pause)) {
        p->wayland=wd_layer_watch(o->output);
        if (!p->wayland) {
            p->release_at=UINT64_MAX;
            return false;
        }
    }
    if (p->duration && p->position>=p->duration) p->position=0;
    release_decoder(p);
    p->sleeping=true;
    p->stopped=false;
    p->release_at=0;
    return true;
}

void wd_player_close(WdPlayer *p)
{
    release_decoder(p);
    if (p->plasma) wd_plasma_drop(p->plasma);
    wd_layer_close(p->wayland);
    if (p->layer) wd_x_drop(p->layer);
    *p=WD_IDLE_PLAYER;
}

void wd_player_gain(WdPlayer *p,const WdOptions *o,unsigned weight)
{
    if (!p->ready || p->socket<0 || p->index<0 || !o->video[p->index]) return;
    int gain=(int)(((unsigned)o->volume*weight+WD_UNITY/2)/WD_UNITY);
    bool enable=o->volume!=0;
    unsigned linear=enable ? wd_pack_weight(weight) : 0;
    unsigned control=((unsigned)o->volume<<16)|linear;
    if (p->gain>=0 && p->gain_command==control) return;
    if (p->worker) send_control(p,WD_RENDER_GAIN,(unsigned)o->volume,linear);
    else if (!enable) {
        if (p->audio) command(p,"{\"command\":[\"set_property\",\"aid\",\"no\"]}\n");
    } else {
        char data[100];
        unsigned value=wd_mpv_level((unsigned)o->volume,linear);
        snprintf(data,sizeof(data),"{\"command\":[\"set_property\",\"volume\",%u.%03u]}\n",
                 value/1000,value%1000);
        command(p,data);
        // Keep both tracks open throughout an overlap, including a zero
        // gain endpoint. Turning sound off explicitly releases the track.
        if (!p->audio) command(p,"{\"command\":[\"set_property\",\"aid\",\"auto\"]}\n");
    }
    p->gain=gain;
    p->gain_command=control;
    p->audio=enable;
}
