#include "release.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

const char *wd_release_target(void)
{
#if defined(WD_IOS)
    return "ios-source.zip";
#elif defined(__APPLE__)
    return "macos-universal.zip";
#else
#if defined(__aarch64__)
#define WD_LINUX "linux-arm64"
#elif defined(__x86_64__)
#define WD_LINUX "linux-x64"
#else
    return nullptr;
#endif
#ifdef WD_LINUX
    char path[128];
    ssize_t n=readlink("/proc/self/exe",path,sizeof(path)-1);
    if (n>0) {
        path[n]=0;
        if (!strcmp(path,"/usr/bin/wallpaperdesk") &&
            !access("/var/lib/dpkg/info/wallpaperdesk.list",R_OK)) return WD_LINUX ".deb";
    }
    return WD_LINUX ".tar.gz";
#endif
#endif
}

bool wd_release_due(WdUpdateMode mode,int64_t checked,int64_t now)
{
    return mode!=WD_UPDATE_MANUAL && now>0 &&
           (checked<=0 || checked>now || now-checked>=WD_CHECK_INTERVAL);
}

bool wd_release_redirect(const char *url,bool catalog)
{
    static const char assets[]="https://release-assets.githubusercontent.com/github-production-release-asset/1516835790/";
    static const char manifest[]=WD_RELEASES_URL "download/v";
    if (!url || !*url || strlen(url)>=WD_LOCATION_LIMIT) return false;
    for (const char *p=url;*p;p++) if (*p<=32 || *p>=127 || *p=='\\' || *p=='#') return false;
    if (!strncmp(url,assets,sizeof(assets)-1)) {
        const char *path=url+sizeof(assets)-1;
        size_t n=strspn(path,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
        return n && (!path[n] || path[n]=='?');
    }
    if (!catalog || strncmp(url,manifest,sizeof(manifest)-1)) return false;
    const char *s=url+sizeof(manifest)-1,*end=strchr(s,'/');
    char version[WD_VERSION_TEXT];
    if (!end || end==s || (size_t)(end-s)>=sizeof(version) || strcmp(end,"/WallpaperDesk.files")) return false;
    memcpy(version,s,(size_t)(end-s));
    version[end-s]=0;
    uint32_t number;
    return wd_version_number(version,&number);
}

static bool fetch(const char *source,unsigned limit,const atomic_bool *cancel,
                  WdBytes receive,void *context)
{
    bool catalog=!strcmp(source,WD_MANIFEST_URL);
    char urls[2][WD_LOCATION_LIMIT];
    const char *url=source;
    for (int i=0;i<4 && !atomic_load(cancel);i++) {
        char *next=urls[i%2];
        next[0]=0;
        int status=wd_net_fetch(url,next,limit,cancel,receive,context);
        if (status==200) return true;
        if (status!=301 && status!=302 && status!=303 && status!=307 && status!=308) break;
        if (!wd_release_redirect(next,catalog)) break;
        url=next;
    }
    return false;
}

typedef struct {
    unsigned char bytes[WD_MANIFEST_LIMIT];
    size_t size;
} Manifest;

static bool collect(void *context,const void *bytes,size_t size)
{
    Manifest *m=context;
    if (size>sizeof(m->bytes)-m->size) return false;
    memcpy(m->bytes+m->size,bytes,size);
    m->size+=size;
    return true;
}

typedef struct { int fd; WdRelease *job; bool storage; } Download;

static bool save(void *context,const void *bytes,size_t size)
{
    Download *d=context;
    unsigned count=atomic_load(&d->job->received);
    if (count>d->job->package.size || size>d->job->package.size-count) return false;
    const unsigned char *p=bytes;
    while (size && !atomic_load(&d->job->cancel)) {
        ssize_t n=write(d->fd,p,size);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) { d->storage=true; return false; }
        p+=n;
        size-=(size_t)n;
        count+=(unsigned)n;
    }
    atomic_store(&d->job->received,count);
    return !size;
}

static bool verify(WdRelease *job,int fd,const char *path)
{
    struct stat s,after;
    unsigned char sha[WD_DIGEST_BYTES];
    return fd>=0 && !fstat(fd,&s) && S_ISREG(s.st_mode) && s.st_size==job->package.size &&
        s.st_uid==geteuid() && !(s.st_mode&0022) && lseek(fd,0,SEEK_SET)==0 &&
        wd_net_digest(fd,&job->cancel,sha) && !memcmp(sha,job->package.sha256,sizeof(sha)) &&
        !lstat(path,&after) && after.st_dev==s.st_dev && after.st_ino==s.st_ino &&
        after.st_size==s.st_size && S_ISREG(after.st_mode);
}

static WdReleaseState download(WdRelease *job)
{
    char url[256];
    if (!wd_package_url(&job->package,url,sizeof(url))) return WD_RELEASE_INVALID;
    char *folder=wd_folder("Updates");
    char *name=wd_child_path(folder,job->package.name);
    char *temp=wd_child_path(folder,".download-XXXXXX");
    free(folder);
    WdReleaseState result=WD_RELEASE_STORAGE;
    if (!temp || !name) goto done;
    // A cached payload is useful only after checking against a fresh,
    // authenticated catalog. Leave any unrelated file alone.
    int fd=open(name,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
    if (fd>=0) {
        result=verify(job,fd,name) ? WD_RELEASE_READY : WD_RELEASE_MISMATCH;
        close(fd);
    } else if (errno==ENOENT) {
        fd=mkstemp(temp);
        if (fd<0) goto done;
        fcntl(fd,F_SETFD,FD_CLOEXEC);
        Download d={.fd=fd,.job=job};
        if (!fetch(url,job->package.size,&job->cancel,save,&d))
            result=d.storage ? WD_RELEASE_STORAGE : WD_RELEASE_OFFLINE;
        else if (!verify(job,fd,temp)) result=WD_RELEASE_MISMATCH;
        else if (!atomic_load(&job->cancel) && !fsync(fd) && !link(temp,name)) result=WD_RELEASE_READY;
        close(fd);
        unlink(temp);
    }
    if (result==WD_RELEASE_READY) {
        job->path=name;
        name=nullptr;
        atomic_store(&job->received,job->package.size);
    }
done:
    free(name);
    free(temp);
    return result;
}

void wd_release_clear(WdRelease *job,bool discard)
{
    if (job->path && discard) {
        int fd=open(job->path,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
        if (fd>=0) {
            if (verify(job,fd,job->path)) unlink(job->path);
            close(fd);
        }
    }
    free(job->path);
    *job=(WdRelease){};
}

void wd_release_run(WdRelease *job,WdReleaseAction action)
{
    if (atomic_load(&job->cancel)) { job->state=WD_RELEASE_CANCELLED; return; }
    if (!wd_net_open() || !wd_release_target()) { job->state=WD_RELEASE_UNAVAILABLE; return; }
    if (action==WD_RELEASE_VERIFY) {
        bool ready=job->path && job->state==WD_RELEASE_READY;
        int fd=ready ? open(job->path,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW) : -1;
        job->state=ready && verify(job,fd,job->path) ? WD_RELEASE_VERIFIED : WD_RELEASE_MISMATCH;
        if (fd>=0) close(fd);
    } else {
        bool authorized=action==WD_RELEASE_GET && job->state==WD_RELEASE_OFFER;
        WdPackage offer=job->package;
        free(job->path);
        job->path=nullptr;
        job->package=(WdPackage){};
        atomic_store(&job->received,0);
        Manifest catalog={};
        if (!fetch(WD_MANIFEST_URL,WD_MANIFEST_LIMIT,&job->cancel,collect,&catalog)) {
            job->state=WD_RELEASE_OFFLINE;
        } else {
            WdUpdateResult result=wd_update_parse(catalog.bytes,catalog.size,wd_release_target(),
                                                  WD_VERSION,wd_net_signature,&job->package);
            if (result==WD_UPDATE_CURRENT) job->state=WD_RELEASE_CURRENT;
            else if (result!=WD_UPDATE_AVAILABLE) job->state=WD_RELEASE_INVALID;
            else if (!authorized || strcmp(offer.name,job->package.name) || offer.size!=job->package.size ||
                    memcmp(offer.sha256,job->package.sha256,sizeof(offer.sha256))) job->state=WD_RELEASE_OFFER;
            else job->state=download(job);
        }
    }
    if (atomic_load(&job->cancel)) job->state=WD_RELEASE_CANCELLED;
}

const char *wd_release_message(WdReleaseState state)
{
    switch (state) {
    case WD_RELEASE_CURRENT: return "Установлена актуальная версия.";
    case WD_RELEASE_OFFER: return "Доступно обновление.";
    case WD_RELEASE_READY: return "Файл загружен. Подпись каталога, размер и SHA-256 проверены.";
    case WD_RELEASE_VERIFIED: return "Пакет проверен.";
    case WD_RELEASE_OFFLINE: return "Не удалось связаться с GitHub. Проверьте подключение и повторите попытку.";
    case WD_RELEASE_UNAVAILABLE: return "Проверка обновлений недоступна в этой системе.";
    case WD_RELEASE_INVALID: return "Не удалось подтвердить подписанный список обновлений.";
    case WD_RELEASE_STORAGE: return "Не удалось сохранить пакет. Проверьте права доступа и свободное место.";
    case WD_RELEASE_MISMATCH: return "Файл не прошёл проверку. Установка отменена.";
    case WD_RELEASE_CANCELLED: return "Загрузка отменена.";
    default: return "Проверка ещё не выполнялась.";
    }
}

int wd_release_cli(void)
{
    WdRelease job={};
    wd_release_run(&job,WD_RELEASE_CHECK);
    puts(wd_release_message(job.state));
    if (job.state!=WD_RELEASE_OFFER && job.state!=WD_RELEASE_CURRENT) return 1;
    printf("installed=%s latest=%s file=%s size=%u\n",WD_VERSION,job.package.version,
           job.package.name,job.package.size);
    return 0;
}
