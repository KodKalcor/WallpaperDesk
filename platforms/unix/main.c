#include "options.h"
#include "export.h"
#include "appearance.h"
#include "gui.h"
#include <sys/socket.h>
#include "player.h"
#include "render.h"
#include "plasma.h"
#include "gnome.h"
#include "x11.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t notify=-1,ending;

static void signal_wakeup(int id)
{
    int saved=errno;
    if (id==SIGINT || id==SIGTERM) ending=1;
    unsigned char byte=(unsigned char)id;
    if (notify>=0) {
        ssize_t ignored=write(notify,&byte,1);
        (void)ignored;
    }
    errno=saved;
}

static bool setup(int channel[2])
{
    if (pipe(channel)) return false;
    for (int i=0;i<2;i++)
        if (fcntl(channel[i],F_SETFD,FD_CLOEXEC)<0 || fcntl(channel[i],F_SETFL,O_NONBLOCK)<0)
            return false;
    notify=channel[1];
    struct sigaction action={.sa_handler=signal_wakeup,.sa_flags=SA_NOCLDSTOP};
    sigemptyset(&action.sa_mask);
    const int events[]={SIGTERM,SIGINT,SIGHUP,SIGUSR1,SIGUSR2,SIGCHLD};
    for (size_t i=0;i<sizeof(events)/sizeof(*events);i++)
        if (sigaction(events[i],&action,nullptr)) return false;
    return signal(SIGPIPE,SIG_IGN)!=SIG_ERR;
}

static bool choose(WdOptions *o)
{
    if (o->backend==WD_DESKTOP) {
        const char *session=getenv("XDG_SESSION_TYPE"),*desktop=getenv("XDG_CURRENT_DESKTOP");
        bool wayland=(session && !strcmp(session,"wayland")) || (!session && getenv("WAYLAND_DISPLAY"));
        if (wayland && desktop && strstr(desktop,"KDE")) {
            fputs("Choose --backend gnome or kde for system photos (persistent), "
                  "--backend shell or plasma with the WallpaperDesk add-on, or --backend preview for a window.\n",stderr);
            return false;
        }
        o->backend=wayland && desktop && strstr(desktop,"GNOME") ? WD_SHELL : wayland ? WD_WAYLAND : WD_X11;
    }
#ifdef WD_NO_WAYLAND
    if (o->backend==WD_WAYLAND || o->backend==WD_SHELL) {
        fputs("This build does not include native Wayland playback.\n",stderr);
        return false;
    }
#endif
    if (o->backend!=WD_WAYLAND && o->backend!=WD_PLASMA && o->backend!=WD_SHELL && strcmp(o->output,"*")) {
        fputs("--output requires Wayland, GNOME Shell or Plasma.\n",stderr);
        return false;
    }
    if (o->backend!=WD_X11 && o->screen) {
        fputs("--screen requires X11. Use --output for Wayland.\n",stderr);
        return false;
    }
    if (o->player!=WD_PLAYER_AUTO && o->backend!=WD_X11) {
        fputs("--player is available for X11 video only.\n",stderr);
        return false;
    }
    if (o->player==WD_PLAYER_GST && strncmp(o->hwdec,"auto",4) && strcmp(o->hwdec,"no")) {
        fputs("Use --hwdec auto or no with GStreamer.\n",stderr);
        return false;
    }
    if (wd_photo_backend(o->backend)) {
        for (unsigned i=0;i<o->plan.deck.count;i++) if (o->video[i]) {
            fputs("This backend accepts photo playlists only.\n",stderr);
            return false;
        }
    }
    return true;
}

static int delay_ms(const WdDeck *deck,const WdPlayer *next,uint64_t now)
{
    if (next->index>=0) {
        if (next->deadline<=now || next->ready || next->failed) return 0;
        return next->deadline==UINT64_MAX ? -1 : (int)(next->deadline-now);
    }
    int delay=wd_deck_wait(deck,now);
    // Daily schedules should notice DST and manual clock changes.
    if (deck->sequence.mode==WD_DAILY && delay>60000) delay=60000;
    return delay;
}

static void reap(WdPlayer *current,WdPlayer *next)
{
    int status;
    pid_t pid;
    while ((pid=waitpid(-1,&status,WNOHANG))>0) {
        wd_player_reaped(current,pid,status);
        wd_player_reaped(next,pid,status);
    }
}

static void report(const WdOptions *o,unsigned code,int index)
{
    if (o->control>=0) {
        WdEvent event={(uint16_t)code,(uint16_t)(index+1)};
        ssize_t ignored=send(o->control,&event,sizeof(event),0);
        (void)ignored;
    }
}

static void settings(WdOptions *o,WdPlayer *p)
{
    if (o->control<0) return;
    int previous=o->volume;
    unsigned char bytes[sizeof(WdPauseSettings)+1];
    ssize_t n;
    while ((n=recv(o->control,bytes,sizeof(bytes),0))>0) {
        if (n==1 && bytes[0]<=100) o->volume=bytes[0];
        if (n!=sizeof(WdPauseSettings)) continue;
        WdPauseSettings change;
        memcpy(&change,bytes,sizeof(change));
        if (change.automatic>1 || change.seconds>WD_UNLOAD_MAX || change.sync_hidden>1 ||
            change.fade_ms>WD_FADE_MAX) continue;
        o->auto_pause=change.automatic!=0;
        o->unload_seconds=change.seconds;
        o->sync_hidden=change.sync_hidden!=0;
        o->fade_ms=change.fade_ms;
        p->release_at=0;
        if (o->backend==WD_PLASMA) wd_plasma_settings();
    }
    if (p->index>=0 && o->video[p->index]) wd_player_volume(p,previous,o->volume);
}

static int display(WdOptions *o,int channel,int x)
{
    WdPlayer current=WD_IDLE_PLAYER,next=WD_IDLE_PLAYER;
    WdDeck *deck=&o->plan.deck;
    bool covered=false,manual=false,previous=false;
    unsigned last_notice=WD_RESUME;
    int appearance=-1,plasma=-1,shell=-1;
    if (o->backend==WD_SHELL) {
        shell=wd_shell_open(o->output);
        if (shell<0) {
            fputs("GNOME Shell needs Wayland, a valid output, libdbus-1 and the enabled WallpaperDesk extension.\n"
                  "Use --backend gnome for persistent photos or --backend preview for a window.\n",stderr);
            return WD_EXIT_SHELL;
        }
    }
    if (o->backend==WD_PLASMA) {
        plasma=wd_plasma_open(o);
        if (plasma<0) {
            fputs("Plasma requires a session bus, libdbus-1 and a single WallpaperDesk controller.\n",stderr);
            return 1;
        }
        fputs("Select the WallpaperDesk wallpaper in Plasma Desktop Settings.\n",stderr);
    }
    if (o->plan.trigger==WD_ON_THEME && deck->count>1) {
        appearance=wd_appearance_open(&deck->dark);
        if (o->verbose) fprintf(stderr,"theme=%s monitor=%s\n",deck->dark ? "dark" : "light",
                                appearance>=0 ? "portal" : "none");
    }
    int requested=wd_deck_start(deck,wd_plan_preset(&o->plan),wd_seed(),-1,wd_local_ms());
    int rc=0;
    while (!ending) {
        bool resized=false;
        if (x>=0 && !wd_x_events(&covered,&resized)) break;
        unsigned char signals[64];
        ssize_t n=read(channel,signals,sizeof(signals));
        for (ssize_t i=0;i<n;i++) {
            int sig=signals[i];
            if (sig==SIGHUP) manual=!manual;
            if (sig==SIGUSR1 || sig==SIGUSR2) {
                int index=wd_deck_move(deck,sig==SIGUSR1 ? 1 : -1);
                if (index>=0) requested=index;
            }
        }
        if (ending) break;
        reap(&current,&next);
        settings(o,&current);
        uint64_t now=wd_now_ms();
        wd_player_update(&current,o,now);
        wd_player_update(&next,o,now);
        if (current.closed && o->backend==WD_PREVIEW) break;
        if (current.failed || current.closed) {
            fprintf(stderr,"Step %d: media player stopped.\n",current.index+1);
            report(o,WD_BAD_STEP,current.index);
            wd_player_close(&current);
            if (next.index<0 && requested==WD_STAY) requested=wd_deck_skip(deck);
        }
        if (resized && requested==WD_STAY) requested=wd_current(&deck->sequence);
        if (requested>=0) wd_player_close(&next);
        if (next.failed || next.closed) {
            fprintf(stderr,"Step %d: failed to load.\n",next.index+1);
            report(o,WD_BAD_STEP,next.index);
            if (next.restoring) wd_player_close(&current);
            wd_player_close(&next);
            requested=wd_deck_skip(deck);
        }
        if (next.ready) {
            wd_player_pause(&current,true);
            wd_player_activate(&next,o);
            wd_player_close(&current);
            current=next;
            next=WD_IDLE_PLAYER;
            now=wd_now_ms();
            if (!current.restoring)
                wd_deck_ready(deck,o->video[current.index],current.duration,now,wd_local_ms());
            else if (o->verbose)
                fprintf(stderr,"restored step=%d start_ms=%llu\n",current.index+1,(unsigned long long)current.position);
            current.restoring=false;
            report(o,WD_READY_STEP,current.index);
            last_notice=WD_READY_STEP;
            if (o->verbose) fprintf(stderr,"ready step=%d type=%s duration_ms=%llu pid=%ld\n",
                    current.index+1,o->video[current.index] ? "video" : "photo",
                    (unsigned long long)current.duration,(long)current.pid);
            if (wd_photo_backend(o->backend) && deck->count==1) break;
        }
        // A prepared surface can completely cover its predecessor. Use only
        // the new surface's visibility once the handover is complete.
        bool hidden=wd_plasma_hidden() || wd_shell_paused(o->auto_pause)
                    || (o->auto_pause && (covered || current.obscured || wd_layer_hidden(current.wayland,now)));
        bool paused=manual || hidden;
        if (plasma>=0) wd_plasma_set(paused,manual,o->volume);
        wd_player_pause(&current,paused);
        if (current.failed) continue;
        if (wd_player_suspend(&current,o,hidden && !manual,now)) {
            if (o->verbose) fprintf(stderr,"released step=%d position_ms=%llu\n",
                                    current.index+1,(unsigned long long)current.position);
            // The compositor may have acknowledged a new watch surface
            // during its initial roundtrip. Re-evaluate it before polling.
            continue;
        }
        bool held=paused || current.stopped || current.sleeping;
        if (held!=previous && o->verbose) fprintf(stderr,"%s\n",held ? "paused" : "resumed");
        bool waiting=plasma>=0 && current.index<0 && wd_plasma_hidden();
        unsigned notice=manual ? WD_HELD : waiting ? WD_PLASMA_WAIT : current.sleeping ? WD_RELEASED :
                        held ? WD_HIDDEN : WD_RESUME;
        if (notice!=last_notice && !(last_notice==WD_READY_STEP && notice==WD_RESUME))
            report(o,notice,current.index);
        last_notice=notice;
        previous=held;
        bool wake=current.sleeping && !paused && next.index<0;
        bool reschedule=wake && (deck->themed || deck->sequence.mode==WD_DAILY);
        if (requested==WD_STAY && next.index<0)
            requested=wd_deck_tick(deck,now,wd_local_ms(),!held || reschedule);
        if (requested==WD_NO_MEDIA) {
            fputs("No further playable steps.\n",stderr);
            if (current.index<0) { rc=1; break; }
            requested=WD_STAY;
        }
        if (requested>=0) {
            if (o->verbose) fprintf(stderr,"preparing step=%d\n",requested+1);
            if (!wd_player_open(&next,o,requested,nullptr)) next.failed=true;
            requested=WD_STAY;
            continue;
        }
        if (wake) {
            // Preroll behind the previous surface. Keep the deck timer frozen
            // until the first new frame is ready and never reset this step.
            if (!wd_player_open(&next,o,current.index,&current)) next.failed=true;
            continue;
        }
        struct pollfd work[]={{channel,POLLIN,0},{x,POLLIN,0},
                              {current.socket,POLLIN,0},{next.socket,POLLIN,0},
                              {wd_layer_fd(current.wayland),POLLIN,0},{o->control,POLLIN,0},
                              {wd_layer_fd(next.wayland),POLLIN,0},
                              {shell,POLLIN,0},
                              {plasma,wd_plasma_pending() ? POLLIN|POLLOUT : POLLIN,0},
                              {appearance,POLLIN,0}};
        now=wd_now_ms();
        int timeout=held && next.index<0 ? -1 : delay_ms(deck,&next,now);
        if (current.release_at && current.release_at!=UINT64_MAX) {
            int until=current.release_at<=now ? 0 : (int)(current.release_at-now);
            if (timeout<0 || until<timeout) timeout=until;
        }
        size_t handles=sizeof(work)/sizeof(*work);
        int count=poll(work,handles,timeout);
        if (count>0 && work[handles-3].revents &&
            ((work[handles-3].revents&(POLLHUP|POLLNVAL|POLLERR)) || !wd_shell_dispatch())) {
            if (o->verbose) fputs("GNOME Shell extension stopped.\n",stderr);
            break;
        }
        if (count>0 && work[handles-2].revents &&
            ((work[handles-2].revents&(POLLHUP|POLLNVAL|POLLERR)) || !wd_plasma_dispatch())) {
            rc=1;
            break;
        }
        if (count>0 && work[handles-1].revents) {
            if ((work[handles-1].revents&(POLLHUP|POLLNVAL|POLLERR)) || !wd_appearance_read(&deck->dark)) {
                wd_appearance_close();
                appearance=-1;
            }
        }
        if (count<0 && errno!=EINTR) { perror("poll"); rc=1; break; }
        if (count>0 && (work[1].revents&(POLLERR|POLLHUP|POLLNVAL))) { rc=1; break; }
    }
    wd_appearance_close();
    wd_player_close(&next);
    wd_player_close(&current);
    wd_plasma_close();
    wd_shell_close();
    return rc;
}

static int play(WdOptions *o)
{
    if (!choose(o)) return 2;
    int channel[2],x=-1;
    if (!setup(channel)) { perror("signal channel"); return 1; }
    if (o->verbose) fprintf(stderr,"WallpaperDesk %s pid=%ld backend=%s hwdec=%s volume=%d\n",
            WD_VERSION,(long)getpid(),wd_backend_name(o->backend),o->hwdec,o->volume);
    int rc=1;
    bool track=(o->auto_pause || o->control>=0) && (o->plan.deck.count>1 || o->video[0]);
    if (o->backend!=WD_X11 || (x=wd_x_open(o->screen,track))>=0)
        rc=display(o,channel[0],x);
    wd_x_close();
    notify=-1;
    close(channel[0]);
    close(channel[1]);
    return rc;
}

int main(int argc,char **argv)
{
    if (argc>1 && !strcmp(argv[1],"--upscale")) return wd_export_cli(argc,argv);
    if (argc>1 && !strcmp(argv[1],"--render")) return wd_render_main(argc,argv);
    WdOptions options;
    bool child=argc>1 && !strcmp(argv[1],"--panel-child");
    int rc;
#ifdef WD_GTK
    if (argc==1 || !strcmp(argv[1],"--gui")) {
        wd_options_init(&options);
        rc=argc>2 ? wd_options_parse(&options,argc-1,argv+1) : 0;
        if (!rc && !options.check) rc=wd_gui(argv[0],&options);
        wd_plan_release(&options.plan);
        return rc;
    }
#endif
    rc=wd_options_parse(&options,argc-child,argv+child);
    options.executable=argv[0];
    if (child && !rc) {
        if (!wd_local_channel(SOCK_DGRAM) || fcntl(3,F_SETFL,O_NONBLOCK)<0) rc=2;
        else options.control=3;
    }
    if (!rc && !options.check) rc=play(&options);
    if (rc) report(&options,WD_BAD_SESSION,-1);
    wd_plan_release(&options.plan);
    return rc;
}
