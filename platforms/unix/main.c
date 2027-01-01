#include "options.h"
#include "export.h"
#include "release.h"
#include "times.h"
#include "appearance.h"
#include "gui.h"
#include "settings.h"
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

static void sooner(int *wait,int ms)
{
    if (ms>=0 && (*wait<0 || ms<*wait)) *wait=ms;
}

static void deadline(int *wait,const WdPlayer *p,uint64_t now)
{
    if (p->index<0) return;
    uint64_t until=p->ready ? p->release_at : p->deadline;
    if (until && until!=UINT64_MAX) sooner(wait,until>now ? (int)(until-now) : 0);
}

static void reap(WdPlayer *p)
{
    // A duration probe owns its own subprocess and exit status.
    if (p->pid<=0) return;
    int status=0;
    pid_t pid=waitpid(p->pid,&status,WNOHANG);
    if (pid>0) wd_player_reaped(p,pid,status);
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
}

typedef struct {
    WdTransition transition;
    WdResume recovery;
    WdLengths lengths;
    uint64_t media[WD_STEPS];
    unsigned deferred; // one-based so an empty Timing has no deferred layer
    uint64_t deferred_position,boundary;
    bool rebuilding,started,midpoint;
} Timing;

static void prepare(WdPlayer *p,const WdOptions *o,int index,bool resume,uint64_t position)
{
    wd_player_close(p);
    if (index<0) return;
    if (o->verbose) fprintf(stderr,"preparing step=%d\n",index+1);
    WdPlayer saved={.position=position};
    if (!wd_player_open(p,o,index,resume ? &saved : nullptr)) p->failed=true;
}

static void restore(WdPlayer *p,const WdOptions *o,int index,uint64_t position,
                    bool initial,bool correct,uint64_t sampled)
{
    // A second cover can arrive between launching a renderer and its first
    // frame. Keep an in-flight request for the right movie. The readiness
    // callback will sample the timeline again before presenting the layer.
    if (initial && p->index==index && p->restoring && !p->ready && !p->failed &&
        p->layer && p->pid>0 && p->socket>=0) {
        if (o->verbose) fprintf(stderr,"reuse pending step=%d pid=%ld\n",index+1,(long)p->pid);
        return;
    }
    // Retiring a different decoder can itself take time. A late seek gets
    // one bounded refinement when even the first correction took >120 ms.
    bool reuse=p->index==index && p->ready && !p->sleeping && !p->failed && index>=0;
    if (reuse && p->duration) {
        uint64_t now=wd_now_ms();
        if (now>sampled) position=wd_media_after(position,now-sampled,p->duration);
    }
    if (reuse) {
        if (!o->video[index]) {
            if (!p->activated) p->restoring=true;
            return;
        }
        if (!initial) {
            if (!correct) return;
            uint64_t delta=p->position>position ? p->position-position : position-p->position;
            if (p->duration) {
                delta%=p->duration;
                if (p->duration-delta<delta) delta=p->duration-delta;
            }
            // Metadata can arrive only after an initial raw seek past EOF.
            // Its remainder looks close even if the decoder clamped to EOF.
            if (delta<=(p->corrected ? 120u : 65u) &&
                (!p->duration || p->position<p->duration)) return;
            if (p->duration && !p->plasma) {
                // A slow cold start tends to delay the exact seek as well.
                // Allow at most a single 25 fps frame on that first retry.
                // A second retry has a measured seek duration to work with.
                uint64_t lead=0;
                if (p->corrected) lead=delta>200 ? 100 : delta/2;
                else if (p->layer && delta>120) lead=40;
                if (position+lead<p->duration) position+=lead;
                if (o->verbose) fprintf(stderr,"resync step=%d delta_ms=%llu seek_ms=%llu\n",
                    index+1,(unsigned long long)delta,(unsigned long long)position);
            }
        }
        p->corrected=!initial;
        if (p->plasma && !initial) {
            p->position=position;
            wd_plasma_seek(p->plasma,position);
            return;
        }
        if (wd_player_seek(p,position)) return;
    }
    prepare(p,o,index,true,position);
}

static void defer_layer(Timing *timing,WdPlayer *next,int index,uint64_t position)
{
    // On a Wayland desktop the mapping order determines stacking. A fast
    // photo must not overtake a video which is still opening after a seek.
    wd_player_close(next);
    timing->deferred=(unsigned)(index+1);
    timing->deferred_position=position;
}

static void announce(const WdOptions *o,WdPlayer *p)
{
    if (p->restoring && o->verbose && o->video[p->index])
        fprintf(stderr,"restored step=%d start_ms=%llu\n",p->index+1,(unsigned long long)p->position);
    p->restoring=false;
    report(o,WD_READY_STEP,p->index);
    if (o->verbose) fprintf(stderr,"ready step=%d type=%s duration_ms=%llu pid=%ld\n",
            p->index+1,o->video[p->index] ? "video" : "photo",
            (unsigned long long)p->duration,(long)p->pid);
}

static void promote(Timing *timing,WdOptions *o,WdPlayer *current,WdPlayer *next,uint64_t now)
{
    wd_transition_commit(&timing->transition,&o->plan.deck,now,wd_local_ms());
    wd_player_pause(current,true);
    wd_player_activate(next,o);
    wd_player_gain(next,o,WD_UNITY);
    wd_player_pause(next,false);
    wd_player_close(current);
    *current=*next;
    *next=WD_IDLE_PLAYER;
    timing->started=timing->midpoint=timing->rebuilding=false;
    announce(o,current);
}

static bool follow(Timing *timing,WdOptions *o,WdPlayer *current,WdPlayer *next,unsigned fade)
{
    WdMoment at;
    WdDeck *deck=&o->plan.deck;
    WdResume *r=&timing->recovery;
    bool initial=!r->pass;
    uint64_t now=wd_now_ms();
    wd_hidden_clock(&r->clock,now,false);
    uint64_t elapsed=r->clock.elapsed;
    for (unsigned i=0;i<deck->count;i++) if (!timing->media[i])
        timing->media[i]=atomic_load(&timing->lengths.durations[i]);
    if (!wd_resume_step(r,&timing->transition,deck,timing->media,now,fade,wd_local_ms(),&at)) return false;
    int front=wd_current(&at.at);
    uint64_t incoming=wd_incoming_position(&at,timing->media);
    if (o->verbose) fprintf(stderr,"%s elapsed_ms=%llu step=%d position_ms=%llu incoming=%d intro_ms=%u\n",
        initial ? "follow" : "recheck",(unsigned long long)elapsed,front+1,
        (unsigned long long)at.position_ms,at.incoming+1,(unsigned)at.intro_ms);
    // If the previous incoming scene is now current, keep its existing
    // decoder. Neither unused intermediate steps nor their audio are started.
    bool ordered=o->backend==WD_SHELL || o->backend==WD_WAYLAND || o->backend==WD_PLASMA;
    bool swapped=next->index==front && current->index!=front;
    if (swapped) {
        WdPlayer old=*current;
        *current=*next;
        *next=old;
    }
    if (o->backend==WD_X11 && (current->sleeping || current->index!=front)) wd_x_stage();
    timing->deferred=0;
    timing->boundary=0;
    timing->rebuilding=true;
    timing->started=timing->midpoint=false;
    // At the very end of a fade, opening an unloaded outgoing movie can
    // cost more than its remaining life. Keep its dormant slot, prepare
    // only its successor and do not present it before the real deadline.
    // The full clock is sampled again when the new decoder is ready.
    if (initial && o->backend==WD_X11 && current->index==front && current->sleeping &&
        current->activated && current->ready && next->index<0 && at.incoming>=0 &&
        o->video[at.incoming] && at.left && at.left<=40) {
        timing->boundary=now+at.left;
        if (o->verbose) fprintf(stderr,"boundary step=%d remaining_ms=%llu\n",
                               front+1,(unsigned long long)at.left);
        prepare(next,o,at.incoming,true,incoming);
        return true;
    }
    if (at.incoming<0) wd_player_close(next);
    else if (ordered && (swapped || current->index!=front || current->sleeping ||
                         (initial && o->backend==WD_PLASMA)))
        defer_layer(timing,next,at.incoming,incoming);
    restore(current,o,front,at.position_ms,initial,r->pass!=0,now);
    if (at.incoming>=0 && !timing->deferred)
        restore(next,o,at.incoming,incoming,initial,r->pass!=0,now);
    return initial || timing->deferred || !current->ready ||
           (at.incoming>=0 && (!next->ready || !timing->transition.primed));
}

static void overlay(Timing *timing,WdOptions *o,WdPlayer *current,WdPlayer *next,unsigned weight)
{
    if (current->layer && next->layer) wd_x_blend(current->layer,next->layer,weight);
    // The GNOME extension lowers every newly mapped desktop window.
    // Its preceding layer fades away above an opaque incoming surface.
    if (o->backend==WD_PLASMA) wd_plasma_blend(current->plasma,next->plasma,weight);
    else if (o->backend==WD_SHELL) {
        wd_player_opacity(next,WD_UNITY);
        wd_player_opacity(current,WD_UNITY-weight);
    } else wd_player_opacity(next,weight);
    wd_player_gain(current,o,WD_UNITY-weight);
    wd_player_gain(next,o,weight);
    if (o->verbose && (!timing->started || (!timing->midpoint && weight>=WD_UNITY/2)))
        fprintf(stderr,"blend from=%d to=%d span_ms=%u weight=%u gains=%d,%d pids=%ld,%ld\n",
            current->index+1,next->index+1,timing->transition.blend.span,weight,
            current->gain,next->gain,(long)current->pid,(long)next->pid);
    timing->started=true;
    if (weight>=WD_UNITY/2) timing->midpoint=true;
}

static int display(WdOptions *o,int channel,int x)
{
    WdPlayer current=WD_IDLE_PLAYER,next=WD_IDLE_PLAYER;
    WdDeck *deck=&o->plan.deck;
    Timing timing={};
    WdTransition *mix=&timing.transition;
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
    // Keep an X11 decoder's initial paused preroll off the desktop until
    // its layer is active and the playlist clock has actually started.
    if (x>=0 && requested>=0 && o->video[requested]) wd_x_stage();
    prepare(&current,o,requested,false,0);
    while (!ending) {
        bool resized=false;
        if (x>=0 && !wd_x_events(&covered,&resized)) break;
        unsigned char signals[64];
        ssize_t n=read(channel,signals,sizeof(signals));
        int direction=0;
        for (ssize_t i=0;i<n;i++) {
            int sig=signals[i];
            if (sig==SIGHUP) manual=!manual;
            if (sig==SIGUSR1 || sig==SIGUSR2) direction=sig==SIGUSR1 ? 1 : -1;
        }
        if (ending) break;
        reap(&current);
        reap(&next);
        int old_fade=o->fade_ms,old_delay=o->unload_seconds;
        bool old_sync=o->sync_hidden;
        settings(o,&current);
        if (old_delay!=o->unload_seconds) next.release_at=0;
        if (!old_sync && o->sync_hidden && current.activated)
            wd_lengths_start(&timing.lengths,o,current.index);
        unsigned fade=o->backend==WD_X11 || current.can_blend ? (unsigned)o->fade_ms : 0;
        if (!o->sync_hidden) timing.recovery=(WdResume){};
        if (old_fade!=o->fade_ms && mix->active && mix->early && !mix->blend.started) {
            wd_transition_cancel(mix,deck);
            wd_player_close(&next);
        }
        uint64_t now=wd_now_ms();
        wd_player_update(&current,o,now);
        wd_player_update(&next,o,now);
        if (current.can_blend) fade=(unsigned)o->fade_ms;
        if (current.closed && o->backend==WD_PREVIEW) break;
        if (current.failed || current.closed) {
            fprintf(stderr,"Step %d: media player stopped.\n",current.index+1);
            report(o,WD_BAD_STEP,current.index);
            wd_transition_cancel(mix,deck);
            wd_player_close(&next);
            requested=wd_deck_skip(deck);
            if (requested<0) { rc=1; break; }
            timing.recovery=(WdResume){};
            timing.rebuilding=false;
            timing.deferred=0;
            prepare(&current,o,requested,false,0);
            continue;
        }
        if (next.failed || next.closed) {
            fprintf(stderr,"Step %d: failed to load.\n",next.index+1);
            report(o,WD_BAD_STEP,next.index);
            requested=wd_transition_skip(mix,deck,now);
            timing.recovery=(WdResume){};
            timing.started=timing.midpoint=timing.rebuilding=false;
            prepare(&next,o,requested,false,0);
            continue;
        }
        if (resized && current.index>=0) {
            wd_transition_cancel(mix,deck);
            wd_player_close(&next);
            prepare(&current,o,current.index,current.activated,current.position);
            timing.rebuilding=true;
            continue;
        }
        if (current.ready && current.duration) timing.media[current.index]=current.duration;
        bool activated=false;
        if (current.ready && !current.activated && (!timing.recovery.pass || current.plasma)) {
            wd_player_activate(&current,o);
            // Raising an X11 layer can block on the X server. Do not start
            // the first playhead until the layer is actually up.
            now=wd_now_ms();
            if (!current.restoring) {
                wd_deck_ready(deck,o->video[current.index],current.duration,now,wd_local_ms());
                if (o->verbose) fprintf(stderr,"timeline_ms=%llu\n",(unsigned long long)now);
            }
            announce(o,&current);
            last_notice=WD_READY_STEP;
            if (wd_photo_backend(o->backend) && deck->count==1) break;
            activated=true;
        }
        if (timing.deferred && current.ready) {
            prepare(&next,o,(int)timing.deferred-1,true,timing.deferred_position);
            timing.deferred=0;
            continue;
        }
        if (next.ready && !mix->primed) {
            if (next.duration) timing.media[next.index]=next.duration;
            wd_transition_ready(mix,deck,now,o->video[next.index],next.duration,!o->video[current.index]);
        }
        if (direction && current.activated && !timing.rebuilding) {
            if (mix->active && mix->primed && mix->blend.started && !manual && !current.sleeping && !next.sleeping) {
                promote(&timing,o,&current,&next,now);
                if (direction>0) continue;
            } else if (mix->active) {
                wd_transition_cancel(mix,deck);
                wd_player_close(&next);
                timing.started=timing.midpoint=false;
            }
            requested=wd_transition_move(mix,deck,now,direction,fade);
            if (requested>=0) {
                timing.recovery=(WdResume){};
                prepare(&next,o,requested,false,0);
                continue;
            }
        }
        bool covered_video=current.obscured || (next.obscured && next.opacity>0)
                           || (next.sleeping && wd_layer_hidden(next.wayland,now));
        bool hidden=wd_plasma_hidden() || wd_shell_paused(o->auto_pause)
                    || (o->auto_pause && (covered || covered_video || wd_layer_hidden(current.wayland,now)));
        bool paused=manual || hidden;
        if (plasma>=0) wd_plasma_set(paused,manual,o->volume);
        bool follow_enabled=o->sync_hidden && !wd_photo_backend(o->backend) && o->backend!=WD_PREVIEW;
        if (paused) wd_resume_hold(&timing.recovery,now,follow_enabled && hidden && !manual &&
                                   (current.activated || timing.rebuilding));
        if (!timing.recovery.pass || !mix->active || next.index<0) timing.boundary=0;
        if (!paused && current.activated && !timing.recovery.pass &&
            (timing.recovery.clock.running || timing.recovery.clock.elapsed) &&
            follow(&timing,o,&current,&next,fade)) continue;
        if (!paused && !timing.boundary && (current.sleeping || next.sleeping)) {
            if (current.sleeping && next.index>=0 && (o->backend==WD_SHELL || o->backend==WD_WAYLAND))
                defer_layer(&timing,&next,next.index,next.position);
            if (current.sleeping) prepare(&current,o,current.index,true,current.position);
            if (next.sleeping) prepare(&next,o,next.index,true,next.position);
            timing.rebuilding=true;
            continue;
        }
        if (timing.rebuilding && now>=timing.boundary && current.ready && (!mix->active || next.ready)) {
            timing.boundary=0;
            if (!paused && timing.recovery.pass) {
                if (follow(&timing,o,&current,&next,fade)) continue;
                timing.recovery=(WdResume){};
                now=wd_now_ms();
            }
            if (!current.activated) {
                wd_player_activate(&current,o);
                announce(o,&current);
                last_notice=WD_READY_STEP;
            }
            timing.rebuilding=false;
        }
        bool held=paused || current.sleeping || timing.rebuilding;
        bool run=current.activated && !held;
        if (current.activated) wd_player_pause(&current,!run);
        if (next.ready && (!run || !mix->blend.started)) wd_player_pause(&next,true);
        if (activated) {
            if (x>=0) wd_x_present();
            wd_lengths_start(&timing.lengths,o,current.index);
        }
        if (current.failed || next.failed) continue;
        bool released=wd_player_suspend(&current,o,hidden && !manual,now);
        if (wd_player_suspend(&next,o,hidden && !manual,now)) released=true;
        if (released) {
            if (o->verbose) fprintf(stderr,"released step=%d position_ms=%llu\n",
                                    current.index+1,(unsigned long long)current.position);
            continue;
        }
        if (held!=previous && o->verbose) fprintf(stderr,"%s\n",held ? "paused" : "resumed");
        bool waiting=plasma>=0 && !current.activated && wd_plasma_hidden();
        unsigned notice=manual ? WD_HELD : waiting ? WD_PLASMA_WAIT : current.sleeping ? WD_RELEASED :
                        held ? WD_HIDDEN : WD_RESUME;
        if (notice!=last_notice && !(last_notice==WD_READY_STEP && notice==WD_RESUME))
            report(o,notice,current.index);
        last_notice=notice;
        previous=held;
        if (current.activated) {
            requested=wd_transition_tick(mix,deck,now,wd_local_ms(),run,fade);
            if (requested>=0) {
                prepare(&next,o,requested,false,0);
                continue;
            }
        }
        int weight=run ? wd_transition_weight(mix,now) : WD_STAY;
        if (weight>=WD_UNITY && next.ready) {
            promote(&timing,o,&current,&next,now);
            continue;
        }
        if (weight>=0 && next.ready) {
            wd_player_pause(&next,false);
            overlay(&timing,o,&current,&next,(unsigned)weight);
        } else if (run) {
            wd_player_opacity(&current,WD_UNITY);
            wd_player_gain(&current,o,WD_UNITY);
        }
        if (x>=0 && current.activated && !timing.rebuilding && !current.sleeping) wd_x_present();
        if (current.failed || next.failed) continue;
        struct pollfd work[]={{channel,POLLIN,0},{x,POLLIN,0},
                              {current.socket,POLLIN,0},{next.socket,POLLIN,0},
                              {wd_layer_fd(current.wayland),POLLIN,0},{o->control,POLLIN,0},
                              {wd_layer_fd(next.wayland),POLLIN,0},
                              {shell,POLLIN,0},
                              {plasma,wd_plasma_pending() ? POLLIN|POLLOUT : POLLIN,0},
                              {appearance,POLLIN,0}};
        now=wd_now_ms();
        int timeout=run ? wd_transition_delay(mix,deck,now,fade) : -1;
        if (weight>=0) sooner(&timeout,16);
        if (timing.boundary && next.ready)
            sooner(&timeout,timing.boundary>now ? (int)(timing.boundary-now) : 0);
        if (run && deck->sequence.mode==WD_DAILY && timeout>60000) timeout=60000;
        deadline(&timeout,&current,now);
        deadline(&timeout,&next,now);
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
    wd_lengths_stop(&timing.lengths);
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
    if (argc==2 && !strcmp(argv[1],"--check-updates")) return wd_release_cli();
    if (argc>1 && !strcmp(argv[1],"--upscale")) return wd_export_cli(argc,argv);
    if (argc>1 && !strcmp(argv[1],"--render")) return wd_render_main(argc,argv);
    WdOptions options;
    bool child=argc>1 && !strcmp(argv[1],"--panel-child");
    int rc;
#ifdef WD_GTK
    if (argc==1 || !strcmp(argv[1],"--gui")) {
        wd_options_init(&options);
        rc=argc>2 ? wd_options_parse(&options,argc-1,argv+1) : 0;
        if (!rc && !options.check) rc=wd_gui(argc,argv,&options);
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
