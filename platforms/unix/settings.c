#include "settings.h"
#include "local.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static WdUserPrefs defaults(void)
{
    return (WdUserPrefs){.mode=WD_UPDATE_ASK,.fade_ms=WD_FADE_DEFAULT,
        .unload_seconds=WD_UNLOAD_DEFAULT,.auto_pause=true,.sync_hidden=true};
}

WdUserPrefs wd_user_read(void)
{
    char *dir=wd_folder("Settings"),*path=wd_child_path(dir,"preferences");
    int fd=path ? open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC) : -1;
    free(path);
    free(dir);
    if (fd<0) return defaults();
    char text[128];
    struct stat s;
    ssize_t n=(!fstat(fd,&s) && S_ISREG(s.st_mode) && s.st_size>0 && s.st_size<(off_t)sizeof(text) &&
               s.st_uid==geteuid() && !(s.st_mode&0022)) ? read(fd,text,sizeof(text)) : 0;
    close(fd);
    if (n<2 || n!=s.st_size || text[n-1]!='\n' || memchr(text,0,(size_t)n)) return defaults();
    text[n-1]=0;
    static const char header[]="WallpaperDesk/1 ";
    if ((size_t)n<=sizeof(header) || strncmp(text,header,sizeof(header)-1)) return defaults();
    const int64_t limit[]={WD_UPDATE_COUNT-1,INT64_MAX,100,WD_FADE_MAX,WD_UNLOAD_MAX,1,1};
    int64_t value[7];
    char *p=text+sizeof(header)-1;
    for (unsigned i=0;i<7;i++) {
        char *end;
        if (*p<'0' || *p>'9') return defaults();
        errno=0;
        value[i]=strtoll(p,&end,10);
        if (errno || value[i]>limit[i] || *end!=(i<6 ? ' ' : 0)) return defaults();
        p=end+1;
    }
    return (WdUserPrefs){(WdUpdateMode)value[0],value[1],(int)value[2],(int)value[3],
                         (int)value[4],value[5]!=0,value[6]!=0};
}

bool wd_user_write(const WdUserPrefs *prefs)
{
    char *dir=wd_folder("Settings"),*path=wd_child_path(dir,"preferences");
    char *temp=wd_child_path(dir,".preferences-XXXXXX");
    int fd=path && temp ? mkstemp(temp) : -1;
    bool ok=false;
    if (fd>=0) {
        fcntl(fd,F_SETFD,FD_CLOEXEC);
        int n=dprintf(fd,"WallpaperDesk/1 %u %lld %d %d %d %d %d\n",(unsigned)prefs->mode,
                      (long long)prefs->checked,prefs->volume,prefs->fade_ms,prefs->unload_seconds,
                      prefs->auto_pause,prefs->sync_hidden);
        ok=!close(fd) && n>0 && rename(temp,path)==0;
        if (!ok) unlink(temp);
    }
    free(temp);
    free(path);
    free(dir);
    return ok;
}

// Flags apply to this invocation. Only explicit changes in the editor are
// persisted, so opening a playlist from a script never rewrites defaults.
void wd_user_apply(const WdUserPrefs *prefs,WdOptions *o,int argc,char **argv)
{
    bool volume=false,unload=false,pause=false,sync=false,fade=false;
    for (int i=1;i<argc && argv[i][0]=='-' && strcmp(argv[i],"--");i++) {
        const char *arg=argv[i];
        if (!strcmp(arg,"--gui")) continue;
        if (!strcmp(arg,"--no-auto-pause")) { pause=true; continue; }
        if (!strcmp(arg,"--software") || !strcmp(arg,"--verbose")) continue;
        if (!strcmp(arg,"--volume")) volume=true;
        if (!strcmp(arg,"--unload-after")) unload=true;
        if (!strcmp(arg,"--fade-ms")) fade=true;
        if (!strcmp(arg,"--sync-hidden")) sync=true;
        i++;
    }
    if (!volume) o->volume=prefs->volume;
    if (!unload) o->unload_seconds=prefs->unload_seconds;
    if (!pause) o->auto_pause=prefs->auto_pause;
    if (!sync) o->sync_hidden=prefs->sync_hidden;
    if (!fade) o->fade_ms=prefs->fade_ms;
}
