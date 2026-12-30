#include "options.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char *const backends[]={"auto","x11","wayland","gnome","kde","preview","plasma","shell","mate","mac"};
static_assert(sizeof(backends)/sizeof(*backends)==WD_MAC+1);
#ifndef __APPLE__
static const char *const accelerators[]={"auto","auto-safe","no","vaapi","nvdec","vdpau","vulkan","drm"};
static const char *const players[]={"auto","mpv","gstreamer"};
#endif

const char *wd_backend_name(WdBackend backend)
{
    return (unsigned)backend<sizeof(backends)/sizeof(*backends) ? backends[backend] : "";
}

static int usage(int rc)
{
    fputs("WallpaperDesk " WD_VERSION "\n"
        "  Developer: KodKalcor   Publisher: VARNETH INTERACTIVE (https://varneth.ru/)\n"
        "  wallpaperdesk [options] -- FILE [FILE ...]\n"
        "  wallpaperdesk [options] --playlist PATH.wdlist\n"
#ifndef WD_IOS
        "  wallpaperdesk --upscale 2x|720|1080|1440|2160 soft|balanced|sharp INPUT [OUTPUT.mp4]\n"
        "  wallpaperdesk --check-updates\n"
#endif
        "  --order loop|shuffle|once|theme    --seconds 0..86400   --volume 0..100\n"
        "  --fit cover|contain|stretch|center    --screen N (1-based)\n"
#ifdef __APPLE__
        "  wallpaperdesk --gui [--playlist PATH.wdlist]\n"
        "  --backend auto|mac|preview\n"
#else
#ifdef WD_GTK
        "  wallpaperdesk --gui [--playlist PATH.wdlist]\n"
#endif
        "  --backend auto|x11|wayland|gnome|kde|mate|plasma|shell|preview   --output NAME (Wayland)\n"
        "  gnome, kde and mate set persistent system photos.\n"
        "  --player auto|mpv|gstreamer    (X11 video)\n"
        "  --hwdec auto|auto-safe|no|vaapi|nvdec|vdpau|vulkan|drm    --software\n"
#endif
        "  --unload-after 1..3600|never   (seconds hidden, default 30)\n"
        "  --fade-ms 0..10000 (default 5000)    --sync-hidden on|off (default on)\n"
        "  --check    --verbose    --no-auto-pause    --help    --version\n"
        "  Signals: USR1 next, USR2 previous, HUP pause/resume, TERM quit.\n"
        "  Daily schedules and per-file settings are read from .wdlist files.\n",
        rc ? stderr : stdout);
    return rc;
}

static int lookup(const char *arg,const char *const *items,size_t count)
{
    for (size_t i=0;i<count;i++) if (!strcmp(items[i],arg)) return (int)i;
    return -1;
}

uint64_t wd_now_ms(void)
{
    struct timespec ts={};
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (uint64_t)ts.tv_sec*1000u+(unsigned)ts.tv_nsec/1000000u;
}

unsigned wd_local_ms(void)
{
    struct timespec ts={};
    struct tm tm={};
    clock_gettime(CLOCK_REALTIME,&ts);
    localtime_r(&ts.tv_sec,&tm);
    unsigned s=(unsigned)(tm.tm_hour*3600+tm.tm_min*60+tm.tm_sec);
    return (s%86400)*1000u+(unsigned)ts.tv_nsec/1000000u;
}

uint32_t wd_seed(void)
{
    struct timespec ts={};
    clock_gettime(CLOCK_REALTIME,&ts);
    return (uint32_t)(ts.tv_nsec^ts.tv_sec^getpid());
}

void wd_options_init(WdOptions *o)
{
    *o=(WdOptions){.control=-1,.hwdec="auto-safe",.output="*",.auto_pause=true,
                   .unload_seconds=WD_UNLOAD_DEFAULT,.fade_ms=WD_FADE_DEFAULT,.sync_hidden=true};
}

bool wd_read_plan(WdPlan *plan,const char *file)
{
    int fd=open(file,O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) return false;
    bool ok=false;
    struct stat s;
    if (!fstat(fd,&s) && S_ISREG(s.st_mode) && s.st_size>0 && s.st_size<=WD_PLAN_LIMIT) {
        size_t bytes=(size_t)s.st_size,have=0;
        char *data=malloc(bytes+1);
        if (data) {
            while (have<bytes) {
                ssize_t n=read(fd,data+have,bytes-have);
                if (n<0 && errno==EINTR) continue;
                if (n<=0) break;
                have+=(size_t)n;
            }
            data[have]=0;
            ok=have==bytes && !memchr(data,0,bytes) && wd_plan_parse(plan,data);
            free(data);
        }
    }
    close(fd);
    return ok;
}

static int kind(const char *path)
{
    const char *ext=strrchr(path,'.');
    if (!ext) return -1;
#ifdef __APPLE__
    if (!strcasecmp(ext,".heic") || !strcasecmp(ext,".heif")) return WD_PHOTO;
#else
    if (!strcasecmp(ext,".ogv")) return WD_VIDEO;
#endif
    if (!strcasecmp(ext,".jpg") || !strcasecmp(ext,".jpeg") || !strcasecmp(ext,".png") ||
        !strcasecmp(ext,".webp") || !strcasecmp(ext,".bmp")) return WD_PHOTO;
    if (!strcasecmp(ext,".mp4") || !strcasecmp(ext,".mov") || !strcasecmp(ext,".m4v") ||
        !strcasecmp(ext,".webm") || !strcasecmp(ext,".mkv")) return WD_VIDEO;
    return -1;
}

int wd_options_resolve(WdOptions *o,const char *playlist)
{
    WdPlan *p=&o->plan;
    char *dir=nullptr;
    if (playlist) {
        dir=realpath(playlist,nullptr);
        if (!dir || !wd_read_plan(p,dir)) {
            fprintf(stderr,"Cannot read playlist: %s\n",playlist);
            free(dir);
            return 2;
        }
        char *end=strrchr(dir,'/');
        if (!end) { free(dir); return 2; }
        end[1]=0;
    }
    if (!wd_steps_valid(p->deck.steps,p->deck.count,p->mode)) { free(dir); return 2; }
    unsigned failed=0;
    for (unsigned i=0;i<p->deck.count;i++) {
        char *name=p->paths[i];
        const char *base=dir && *name!='/' ? dir : "";
        size_t size=strlen(base)+strlen(name)+1;
        char *path=malloc(size);
        if (!path) { free(dir); return 1; }
        snprintf(path,size,"%s%s",base,name);
        char *resolved=realpath(path,nullptr);
        free(path);
        struct stat st;
        int type=kind(name);
        if (!resolved || type<0 || stat(resolved,&st)!=0 || !S_ISREG(st.st_mode) ||
            st.st_size<=0 || access(resolved,R_OK)!=0) {
            fprintf(stderr,"Step %u: unsupported or missing local file: %s\n",i+1,name);
            free(resolved);
            resolved=nullptr;
            failed++;
        }
        free(name);
        p->paths[i]=resolved;
        o->video[i]=type==WD_VIDEO;
    }
    free(dir);
    if (failed==p->deck.count || (o->check && failed)) return 1;
    if (o->check) {
        printf("WallpaperDesk %s: %u steps, %s, volume=%d\n",WD_VERSION,p->deck.count,
               p->trigger==WD_ON_THEME ? "theme" : p->trigger==WD_ON_SIGNIN ? "loop (signin)" :
               wd_order_text(p->mode),o->volume);
        for (unsigned i=0;i<p->deck.count;i++) {
            const WdStep *step=&p->deck.steps[i];
            printf("%u\t%s\t%02u:%02u\t%us\t%s\t%s\n",i+1,o->video[i] ? "video" : "photo",
                   step->minute/60,step->minute%60,step->seconds,wd_fit_text(step->fit),p->paths[i]);
        }
    }
    return 0;
}

#ifndef __APPLE__
static bool output_name(const char *text)
{
    return *text && *text!='-' && strlen(text)<WD_DISPLAY && !strpbrk(text,"\r\n\t");
}

#endif

int wd_options_parse(WdOptions *o,int argc,char **argv)
{
    wd_options_init(o);
    int fit=WD_COVER,seconds=0;
    const char *playlist=nullptr;
    bool files=false,defaults=false;
    for (int i=1;i<argc;i++) {
        const char *a=argv[i];
        if (files || *a!='-') {
            files=true;
            if (playlist || !wd_plan_add(&o->plan,a,(unsigned)seconds,0,(WdFit)fit)) return usage(2);
            continue;
        }
        if (!strcmp(a,"--")) { files=true; continue; }
        if (!strcmp(a,"--help") || !strcmp(a,"-h")) { o->check=true; return usage(0); }
        if (!strcmp(a,"--version")) {
            printf("WallpaperDesk %s | Developer: KodKalcor | Publisher: VARNETH INTERACTIVE\n",WD_VERSION);
            o->check=true;
            return 0;
        }
        if (!strcmp(a,"--verbose")) { o->verbose=true; continue; }
        if (!strcmp(a,"--check")) { o->check=true; continue; }
        if (!strcmp(a,"--no-auto-pause")) { o->auto_pause=false; continue; }
#ifndef __APPLE__
        if (!strcmp(a,"--software")) { o->software=true; continue; }
#endif
        if (++i>=argc) return usage(2);
        const char *arg=argv[i];
        if (!strcmp(a,"--playlist")) {
            if (playlist) return usage(2);
            playlist=arg;
        } else if (!strcmp(a,"--volume")) {
            if ((o->volume=wd_decimal(arg,100))<0) return usage(2);
        } else if (!strcmp(a,"--seconds")) {
            if ((seconds=wd_decimal(arg,86400))<0) return usage(2);
            defaults=true;
        } else if (!strcmp(a,"--fit")) {
            if ((fit=wd_plan_fit(arg))<0) return usage(2);
            defaults=true;
        } else if (!strcmp(a,"--order")) {
            int m=!strcmp(arg,"theme") ? WD_PRESET_THEME : wd_plan_order(arg);
            if (m==WD_DAILY || !wd_plan_choose(&o->plan,m)) return usage(2);
            defaults=true;
        } else if (!strcmp(a,"--backend")) {
            int b=lookup(arg,backends,sizeof(backends)/sizeof(*backends));
#ifdef __APPLE__
            if (b!=WD_MAC && b!=WD_PREVIEW && b!=WD_DESKTOP) return usage(2);
#else
            if (b<0 || b==WD_MAC) return usage(2);
#endif
            o->backend=(WdBackend)b;
        } else if (!strcmp(a,"--screen")) {
            if ((o->screen=wd_decimal(arg,64))<1) return usage(2);
#ifndef __APPLE__
        } else if (!strcmp(a,"--output")) {
            if (!output_name(arg)) return usage(2);
            o->output=arg;
        } else if (!strcmp(a,"--hwdec")) {
            if (lookup(arg,accelerators,sizeof(accelerators)/sizeof(*accelerators))<0) return usage(2);
            o->hwdec=arg;
        } else if (!strcmp(a,"--player")) {
            int choice=lookup(arg,players,sizeof(players)/sizeof(*players));
            if (choice<0) return usage(2);
            o->player=choice;
#endif
        } else if (!strcmp(a,"--sync-hidden")) {
            if (strcmp(arg,"on") && strcmp(arg,"off")) return usage(2);
            o->sync_hidden=!strcmp(arg,"on");
        } else if (!strcmp(a,"--fade-ms")) {
            if ((o->fade_ms=wd_decimal(arg,WD_FADE_MAX))<0) return usage(2);
        } else if (!strcmp(a,"--unload-after")) {
            if (!strcmp(arg,"never")) o->unload_seconds=0;
            else if ((o->unload_seconds=wd_decimal(arg,WD_UNLOAD_MAX))<1) return usage(2);
        } else return usage(2);
    }
    if ((playlist && defaults) || (!playlist && !o->plan.deck.count)) return usage(2);
    if (o->software) o->hwdec="no";
    return wd_options_resolve(o,playlist);
}

// fd is consumed on every path. The caller creates a private temporary file
// and renames it only if the entire list has been written.
bool wd_plan_write(const WdPlan *plan,int fd,const char *folder)
{
    FILE *stream=fdopen(fd,"wb");
    if (!stream) { close(fd); return false; }
    size_t base=folder ? strlen(folder) : 0;
    bool ok=wd_steps_valid(plan->deck.steps,plan->deck.count,plan->mode) &&
        fprintf(stream,"WallpaperDesk/1\t%s\n%s",wd_order_text(plan->mode),wd_trigger_line(plan->trigger))>0;
    for (unsigned i=0;ok && i<plan->deck.count;i++) {
        const WdStep *step=&plan->deck.steps[i];
        const char *path=plan->paths[i];
        if (!path || !*path || strpbrk(path,"\r\n\t")) { ok=false; break; }
        if (base && !strncmp(path,folder,base) && path[base]=='/') path+=base+1;
        ok=fprintf(stream,"%u\t%02u:%02u\t%s\t%s\n",step->seconds,step->minute/60,
                   step->minute%60,wd_fit_text(step->fit),path)>0;
    }
    off_t size=ftello(stream);
    ok=ok && size>0 && size<=WD_PLAN_LIMIT && !fflush(stream);
    return fclose(stream)==0 && ok;
}
