#include "export.h"
#include "local.h"
#include "options.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef WD_IOS
#include "release.h"
#endif

#define INPUT_OPTIONS "-protocol_whitelist","file","-format_whitelist","mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,ogg"
#ifdef __APPLE__
#define MTIME(s) ((s).st_mtimespec)
#else
#define MTIME(s) ((s).st_mtim)
#endif

typedef WdMovie Movie;
static WdToolResult probe(const char *path,Movie *m,const atomic_bool *cancel);

#ifndef WD_IOS
typedef struct {
    char text[32768];
    size_t size;
} Probe;

static bool receive(void *context,const void *bytes,size_t size)
{
    Probe *p=context;
    if (size>=sizeof(p->text)-p->size || memchr(bytes,0,size)) return false;
    memcpy(p->text+p->size,bytes,size);
    p->size+=size;
    return true;
}

// The system locale may use a decimal comma. Probe output always uses a dot.
static uint64_t millis(const char *value)
{
    if (!value || *value<'0' || *value>'9') return 0;
    uint64_t ms=0;
    while (*value>='0' && *value<='9') {
        ms=10*ms+(*value++-'0');
        if (ms>7*86400) return 0;
    }
    ms*=1000;
    if (*value=='.') {
        value++;
        for (int k=100; k && *value>='0' && *value<='9'; k/=10) ms+=(*value++-'0')*k;
        if (*value>='5' && *value<='9') ms++;
    }
    return ms;
}

static WdToolResult probe_external(const char *path,Movie *m,const atomic_bool *cancel)
{
    char *argv[]={"ffprobe","-v","error",INPUT_OPTIONS,"-show_entries",
        "stream=codec_name,codec_type,width,height,duration,color_transfer,sample_aspect_ratio:"
        "stream_side_data=rotation:format=duration","-of","default","-i",(char *)path,nullptr};
    Probe p={};
    WdToolResult result=wd_tool(argv,15000,cancel,receive,&p);
    if (result!=WD_TOOL_OK) return result;
    Movie track={};
    bool format=false;
    uint64_t duration=0;
    char *save=nullptr;
    for (char *s=strtok_r(p.text,"\r\n",&save);s;s=strtok_r(nullptr,"\r\n",&save)) {
        if (!strcmp(s,"[STREAM]")) { track=(Movie){}; continue; }
        if (!strcmp(s,"[FORMAT]")) { format=true; continue; }
        if (!strcmp(s,"[/STREAM]")) {
            if (track.video && !m->video) {
                track.audio=m->audio;
                track.aac=m->aac;
                *m=track;
            } else if (track.audio && !m->audio) {
                m->audio=true;
                m->aac=track.aac;
            }
            continue;
        }
        char *value=strchr(s,'=');
        if (!value) continue;
        *value++=0;
        if (!strcmp(s,"duration")) {
            if (format) duration=millis(value);
            else track.ms=millis(value);
        } else if (!strcmp(s,"codec_type")) {
            track.video=!strcmp(value,"video");
            track.audio=!strcmp(value,"audio");
        } else if (!strcmp(s,"codec_name")) {
            track.aac=!strcmp(value,"aac");
            track.h264=!strcmp(value,"h264");
        } else if (!strcmp(s,"width")) track.w=wd_decimal(value,65535);
        else if (!strcmp(s,"height")) track.h=wd_decimal(value,65535);
        else if (!strcmp(s,"rotation")) track.turn=(int)(strtol(value,nullptr,10)%360);
        else if (!strcmp(s,"sample_aspect_ratio")) track.anamorphic=strcmp(value,"1:1") && strcmp(value,"N/A");
        else if (!strcmp(s,"color_transfer")) track.hdr=!strcmp(value,"smpte2084") || !strcmp(value,"arib-std-b67");
    }
    if (!m->ms) m->ms=duration;
    if (m->turn%180) { int w=m->w; m->w=m->h; m->h=w; }
    return m->video && m->ms && m->w>0 && m->h>0 ? WD_TOOL_OK : WD_TOOL_FAILED;
}

uint64_t wd_local_duration(const char *file,const atomic_bool *cancel)
{
    Movie movie={};
    struct stat s;
    return file && *file=='/' && !stat(file,&s) && S_ISREG(s.st_mode) &&
           probe(file,&movie,cancel)==WD_TOOL_OK ? movie.ms : 0;
}

typedef struct {
    WdExport *job;
    uint64_t length;
    char line[256];
    size_t n;
} Progress;

static bool progress(void *context,const void *bytes,size_t size)
{
    Progress *p=context;
    const unsigned char *data=bytes;
    for (size_t i=0;i<size;i++) {
        if (data[i]!='\n') {
            if (p->n<sizeof(p->line)-1) p->line[p->n++]=(char)data[i];
            continue;
        }
        p->line[p->n]=0;
        p->n=0;
        if (!strncmp(p->line,"out_time_us=",12)) {
            long long us=strtoll(p->line+12,nullptr,10);
            if (us<=0) continue;
            uint64_t permille=(uint64_t)us/p->length;
            atomic_store(&p->job->permille,permille>995 ? 995 : (int)permille);
        }
    }
    return true;
}

static void video_filter(const WdExport *job,char *filters,size_t capacity)
{
    const char *detail[]={"",",unsharp=5:5:0.35:3:3:0",",unsharp=5:5:0.7:3:3:0"};
    snprintf(filters,capacity,"scale=%d:%d:flags=lanczos+accurate_rnd,setsar=1%s",
             job->width,job->height,detail[job->detail]);
}

typedef struct {
    WdComparison *pair;
    size_t bytes,received;
} Patches;

static bool patches(void *context,const void *data,size_t size)
{
    Patches *p=context;
    const unsigned char *src=data;
    if (size>2*p->bytes-p->received) return false;
    // A single pipe read can straddle the two images. Their destinations
    // are fixed-capacity arrays even when the visible rectangles are small.
    while (size) {
        size_t index=p->received/p->bytes,offset=p->received%p->bytes;
        size_t n=size<p->bytes-offset ? size : p->bytes-offset;
        memcpy((unsigned char *)p->pair->pixels[index]+offset,src,n);
        p->received+=n;
        src+=n;
        size-=n;
    }
    return true;
}

static WdToolResult preview_external(WdExport *job,const Movie *before,char *input)
{
    int w=job->width<WD_PATCH_WIDTH ? job->width : WD_PATCH_WIDTH;
    int h=job->height<WD_PATCH_HEIGHT ? job->height : WD_PATCH_HEIGHT;
    uint64_t ms=wd_export_time(before->ms,job->sample);
    char at[32],filters[196],both[768];
    snprintf(at,sizeof(at),"%llu.%03u",(unsigned long long)(ms/1000),(unsigned)(ms%1000));
    video_filter(job,filters,sizeof(filters));
    // Split a single decoded picture. Match the encoder's output format
    // before cropping so even a 4K unsharp pass sees its true neighbours.
    snprintf(both,sizeof(both),
             "[0:v:0]split=2[a][b];"
             "[a]scale=%d:%d:flags=bilinear,setsar=1,format=yuv420p,crop=%d:%d,format=bgra[l];"
             "[b]%s,format=yuv420p,crop=%d:%d,format=bgra[r];[l][r]vstack=inputs=2[pair]",
             job->width,job->height,w,h,filters,w,h);
    char *argv[]={"ffmpeg","-v","error","-nostdin","-nostats","-ss",at,
        "-threads","2",INPUT_OPTIONS,"-i",input,"-filter_complex_threads","2",
        "-filter_complex",both,"-map","[pair]","-frames:v","1","-an","-threads:v","1",
        "-c:v","rawvideo","-pix_fmt","bgra","-f","rawvideo","pipe:1",nullptr};
    Patches p={.pair=job->comparison,.bytes=(size_t)w*h*4};
    WdToolResult run=wd_tool(argv,30000,&job->cancel,patches,&p);
    if (run!=WD_TOOL_OK) return run;
    if (p.received!=2*p.bytes) return WD_TOOL_FAILED;
    p.pair->width=w;
    p.pair->height=h;
    return WD_TOOL_OK;
}

static WdToolResult encode_external(WdExport *job,const Movie *before,char *input,char *output)
{
    if (job->comparison) return preview_external(job,before,input);
    // One decoding path keeps original PTS for variable frame rate material.
    // Tone and chroma are untouched by the optional luma sharpening pass.
    char filters[196];
    video_filter(job,filters,sizeof(filters));
    char *argv[]={"ffmpeg","-v","error","-nostdin","-nostats","-progress","pipe:1",
        "-threads","2",INPUT_OPTIONS,"-i",input,"-map","0:v:0","-map","0:a:0?",
        "-map_metadata","-1","-map_chapters","-1","-filter_threads","2","-vf",filters,
        "-fps_mode","passthrough","-c:v","libx264","-preset","veryfast","-crf","17",
        "-pix_fmt","yuv420p","-threads:v","3","-c:a",before->aac ? "copy" : "aac",
        "-movflags","+faststart","-f","mp4","-n",output,nullptr};
    Progress stream={.job=job,.length=before->ms};
    return wd_tool(argv,120000,&job->cancel,progress,&stream);
}
#endif

static WdToolResult probe(const char *path,Movie *m,const atomic_bool *cancel)
{
    if (atomic_load(cancel)) return WD_TOOL_CANCELLED;
#ifdef __APPLE__
    Movie info={};
    if (wd_av_probe(path,&info)) {
#ifndef WD_IOS
        if (info.audio && !info.aac) return probe_external(path,m,cancel);
#endif
        info.native=true;
        *m=info;
        return WD_TOOL_OK;
    }
#endif
#ifdef WD_IOS
    return WD_TOOL_FAILED;
#else
    return probe_external(path,m,cancel);
#endif
}

static WdToolResult encode(WdExport *job,const Movie *before,char *input,char *output)
{
#ifdef __APPLE__
    if (before->native)
        return wd_av_encode(job,before,input,output) ? WD_TOOL_OK : WD_TOOL_FAILED;
#endif
#ifdef WD_IOS
    return WD_TOOL_FAILED;
#else
    return encode_external(job,before,input,output);
#endif
}

static bool same_input(const char *path,const struct stat *a)
{
    struct stat b;
    return !stat(path,&b) && a->st_dev==b.st_dev && a->st_ino==b.st_ino &&
        a->st_size==b.st_size && MTIME(*a).tv_sec==MTIME(b).tv_sec && MTIME(*a).tv_nsec==MTIME(b).tv_nsec;
}

static char *cache_name(const char *path,const struct stat *s,const WdExport *job)
{
    const char *names[]={"Мягко","Баланс","Чётко"};
#ifdef WD_IOS
    (void)s;
    // The portable iOS playlist stores leaf names, so keep completed files
    // directly in Documents. Hash file contents locally, never a URL.
    unsigned char hash[WD_DIGEST_BYTES];
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return nullptr;
    bool read_ok=wd_net_open() && wd_net_digest(fd,&job->cancel,hash);
    close(fd);
    if (!read_ok) return nullptr;
    char *dir=wd_child_path(getenv("HOME"),"Documents");
#else
    char *dir=wd_folder("Upscaled");
#endif
    if (!dir) return nullptr;
    char name[256];
    const char *base=strrchr(path,'/');
    base=base ? base+1 : path;
    size_t size=strlen(base);
    const char *dot=strrchr(base,'.');
    if (dot && dot!=base) size=(size_t)(dot-base);
    if (size>80) {
        size=80;
        while (size && ((unsigned char)base[size]&0xc0)==0x80) size--;
    }
#ifdef WD_IOS
    char stamp[25];
    for (unsigned i=0;i<12;i++) snprintf(stamp+2*i,3,"%02x",(unsigned)hash[i]);
    snprintf(name,sizeof(name),"%.*s · %d×%d · %s · %s.mp4",
             (int)size,base,job->width,job->height,names[job->detail],stamp);
    char *result=wd_child_path(dir,name);
    free(dir);
    return result;
#else
    snprintf(name,sizeof(name),"v1-%llx-%llx-%llx-%llx-%lx-%u",
            (unsigned long long)s->st_dev,(unsigned long long)s->st_ino,
            (unsigned long long)s->st_size,(unsigned long long)MTIME(*s).tv_sec,
            (unsigned long)MTIME(*s).tv_nsec,(unsigned)job->detail);
    char *bucket=wd_child_path(dir,name);
    free(dir);
    struct stat st;
    if (!bucket || (mkdir(bucket,0700) && errno!=EEXIST) || lstat(bucket,&st) || !S_ISDIR(st.st_mode) ||
        st.st_uid!=geteuid() || (st.st_mode&0022)) { free(bucket); return nullptr; }
    snprintf(name,sizeof(name),"%.*s · %d×%d · %s.mp4",(int)size,base,job->width,job->height,names[job->detail]);
    char *result=wd_child_path(bucket,name);
    free(bucket);
    return result;
#endif
}

static bool valid_copy(const char *file,const Movie *before,const WdExport *job)
{
    Movie after={};
    return probe(file,&after,&job->cancel)==WD_TOOL_OK && after.h264 && !after.turn &&
           after.w==job->width && after.h==job->height && after.audio==before->audio &&
           (!after.audio || after.aac) && after.ms+334>=before->ms && after.ms<=before->ms+334;
}

WdExportResult wd_export(WdExport *job)
{
    if (!job || !job->input || (unsigned)job->detail>=WD_DETAIL_COUNT) return WD_EXPORT_MEDIA;
    job->cached=false;
    job->path=nullptr;
    atomic_store(&job->permille,0);
    if (job->comparison) {
        job->comparison->width=job->comparison->height=0;
        if (job->sample>2 || job->destination) return WD_EXPORT_FRAME;
    }
    WdExportResult result=WD_EXPORT_MEDIA;
    char *input=realpath(job->input,nullptr),*output=nullptr,*folder=nullptr,*temp=nullptr,*work=nullptr;
    struct stat stamp,original;
    Movie movie={};
    bool created=false;
    if (!input || stat(input,&stamp) || !S_ISREG(stamp.st_mode) || stamp.st_size<=0) goto done;
    WdToolResult check=probe(input,&movie,&job->cancel);
    if (check==WD_TOOL_MISSING) { result=WD_EXPORT_TOOLS; goto done; }
    if (check!=WD_TOOL_OK || movie.hdr || movie.turn%90 || movie.anamorphic) goto done;
    if (movie.native && movie.audio && !movie.aac) { result=WD_EXPORT_AUDIO; goto done; }
    WdScaleTarget target=(WdScaleTarget)job->target;
    if (job->target==WD_EXPORT_SCREEN) {
        if (job->screen.w<=0 || job->screen.h<=0 || (unsigned)job->fit>=WD_FIT_COUNT) {
            result=WD_EXPORT_NO_SCREEN;
            goto done;
        }
        WdScaleChoice choice=wd_scale_choice(movie.w,movie.h,&job->screen,1,job->fit,(1u<<WD_SCALE_COUNT)-1);
        if (choice.original_fits) { result=WD_EXPORT_FITS; goto done; }
        target=choice.target;
    }
    if (!wd_scale_dimensions(movie.w,movie.h,target,&job->width,&job->height)) {
        result=WD_EXPORT_SIZE;
        goto done;
    }
    if (job->comparison) {
        // Do not create a cache directory, hash a movie or open a writer.
        WdToolResult frame=encode(job,&movie,input,nullptr);
        result=frame==WD_TOOL_MISSING ? WD_EXPORT_TOOLS : WD_EXPORT_FRAME;
        if (frame==WD_TOOL_OK && !atomic_load(&job->cancel))
            result=same_input(input,&stamp) ? WD_EXPORT_READY : WD_EXPORT_CHANGED;
        if (result!=WD_EXPORT_READY) job->comparison->width=job->comparison->height=0;
        goto done;
    }
    result=WD_EXPORT_STORAGE;
    if (job->destination) {
        const char *dot=strrchr(job->destination,'.');
        if (!dot || strcasecmp(dot,".mp4")) goto done;
        output=strdup(job->destination);
    } else output=cache_name(input,&stamp,job);
    if (!output || !(folder=strdup(output))) goto done;
    if (!lstat(output,&original)) {
        result=WD_EXPORT_EXISTS;
        if (!job->destination && S_ISREG(original.st_mode) && valid_copy(output,&movie,job)) {
            if (!same_input(input,&stamp)) { result=WD_EXPORT_CHANGED; goto done; }
            job->cached=true;
            result=WD_EXPORT_READY;
        }
        goto done;
    }
    if (errno!=ENOENT) goto done;
    char *slash=strrchr(folder,'/');
    if (slash) slash[1]=0;
    else strcpy(folder,".");
    work=wd_child_path(folder,".wallpaperdesk-XXXXXX");
    if (!work || !mkdtemp(work)) goto done;
    created=true;
    // Keep leading '-' and ':' in user filenames literal.
    char *resolved=realpath(work,nullptr);
    if (!resolved) goto done;
    temp=wd_child_path(resolved,"render.mp4");
    free(resolved);
    if (!temp) goto done;
    WdToolResult run=encode(job,&movie,input,temp);
    if (run!=WD_TOOL_OK) {
        result=run==WD_TOOL_MISSING ? WD_EXPORT_TOOLS : WD_EXPORT_ENCODE;
        goto done;
    }
    if (!valid_copy(temp,&movie,job)) { result=WD_EXPORT_VALIDATE; goto done; }
    if (!same_input(input,&stamp)) { result=WD_EXPORT_CHANGED; goto done; }
    if (atomic_load(&job->cancel)) goto done;
    // link() is an atomic no-replace publish on the destination filesystem.
    // A competing identical job can win without clobbering a user file.
    if (link(temp,output)) {
        if (errno!=EEXIST) goto done;
        if (job->destination || lstat(output,&original) || !S_ISREG(original.st_mode) ||
            !valid_copy(output,&movie,job)) { result=WD_EXPORT_EXISTS; goto done; }
        job->cached=true;
    }
    result=WD_EXPORT_READY;
done:
    if (temp) unlink(temp);
    if (created) rmdir(work);
    free(work);
    free(temp);
    free(input);
    free(folder);
    if (result==WD_EXPORT_READY) {
        job->path=output;
        atomic_store(&job->permille,1000);
    } else {
        free(output);
        if (atomic_load(&job->cancel)) result=WD_EXPORT_CANCELLED;
    }
    return result;
}

const char *wd_export_message(WdExportResult result)
{
    static const char *const text[]={
        "Копия готова", "Обработка отменена",
        "Установите FFmpeg 5.1 или новее с ffprobe и libx264.",
        "Нужно локальное SDR-видео с квадратными пикселями.",
        "Выберите разрешение выше исходного в пределах 4K. Нужны чётные размеры кадра.",
        "Проверьте свободное место и права на папку. Для копии нужен файл MP4.",
        "Файл уже существует. Выберите другое имя.",
        "Не удалось записать MP4. Проверьте свободное место и поддержку кодирования H.264.",
        "Исходное видео изменилось. Повторите обработку.",
        "Проверка готового видео не пройдена. Исходный файл сохранён.",
        "Для сохранения звука на этом устройстве нужна дорожка AAC.",
        "Не удалось получить кадр. Выберите другой момент видео.",
        "Исходного размера достаточно. Для увеличения выберите размер вручную.",
        "Не удалось определить размер экрана. Выберите разрешение вручную."
    };
    return (unsigned)result<sizeof(text)/sizeof(*text) ? text[result] : text[WD_EXPORT_ENCODE];
}

#ifndef WD_IOS
static WdExport cli;

static void stop(int unused)
{
    (void)unused;
    atomic_store(&cli.cancel,true);
}

int wd_export_cli(int argc,char **argv)
{
    if (argc!=5 && argc!=6) goto usage;
    const char *sizes[]={"2x","720","1080","1440","2160"};
    const char *details[]={"soft","balanced","sharp"};
    int target=0,detail=0;
    while (target<WD_SCALE_COUNT && strcmp(argv[2],sizes[target])) target++;
    while (detail<WD_DETAIL_COUNT && strcmp(argv[3],details[detail])) detail++;
    if (target==WD_SCALE_COUNT || detail==WD_DETAIL_COUNT) goto usage;
    cli.input=argv[4];
    cli.destination=argc==6 ? argv[5] : nullptr;
    cli.target=(WdScaleTarget)target;
    cli.detail=(WdDetail)detail;
    signal(SIGINT,stop);
    signal(SIGTERM,stop);
    WdExportResult result=wd_export(&cli);
    if (result!=WD_EXPORT_READY) {
        fprintf(stderr,"%s\n",wd_export_message(result));
        return result==WD_EXPORT_CANCELLED ? 130 : 1;
    }
    printf("%s\t%dx%d\t%s\n",cli.cached ? "cached" : "created",cli.width,cli.height,cli.path);
    free(cli.path);
    return 0;
usage:
    fputs("wallpaperdesk --upscale 2x|720|1080|1440|2160 soft|balanced|sharp INPUT [OUTPUT.mp4]\n",stderr);
    return 2;
}

#endif
