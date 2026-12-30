// Offline state-machine test. The transport and signature provider are test
// doubles. The separate package test uses the real platform verification API.
#include "release.h"
#include "settings.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr,"release:%d: %s\n",__LINE__,#condition); return 1; } } while (0)

static unsigned requests,downloads;
static bool trusted=true,redirect=true,corrupt=false,missing=false,partial=false;
static const char *version="10.1.0";

bool wd_net_open(void) { return true; }
bool wd_net_signature(const unsigned char *data,size_t size,const unsigned char signature[WD_SIGNATURE_BYTES])
{
    return trusted && data && size>32 && signature[0]==0xab;
}
bool wd_net_digest(int fd,const atomic_bool *cancel,unsigned char result[WD_DIGEST_BYTES])
{
    char bytes[8];
    if (atomic_load(cancel) || read(fd,bytes,sizeof(bytes))!=sizeof(bytes)) return false;
    memset(result,!memcmp(bytes,"abcdefgh",8) ? 0xab : 0xcd,WD_DIGEST_BYTES);
    return true;
}
int wd_net_fetch(const char *url,char location[WD_LOCATION_LIMIT],unsigned limit,
                 const atomic_bool *cancel,WdBytes receive,void *context)
{
    if (atomic_load(cancel)) return 0;
    requests++;
    if (strstr(url,"WallpaperDesk.files")) {
        if (!strcmp(url,WD_MANIFEST_URL)) {
            if (redirect) snprintf(location,WD_LOCATION_LIMIT,WD_RELEASES_URL "download/v%s/WallpaperDesk.files",version);
            else strcpy(location,"https://outside.invalid/catalog");
            return 302;
        }
        char hex[WD_SIGNATURE_BYTES*2+1],data[WD_MANIFEST_LIMIT];
        for (size_t i=0;i<sizeof(hex)-1;i++) hex[i]=i%2 ? 'b' : 'a';
        hex[sizeof(hex)-1]=0;
        int n=snprintf(data,sizeof(data),"WallpaperDesk updates 1\nversion %s\nfile %s 8 %.64s\nsignature %s\n",
                       version,missing ? "other.zip" : wd_release_target(),hex,hex);
        return n>0 && n<=(int)limit && receive(context,data,(size_t)n) ? 200 : 0;
    }
    downloads++;
    if (limit!=8 || !strstr(url,wd_release_target())) return 0;
    if (!receive(context,corrupt ? "xxxx" : "abcd",4)) return 0;
    return partial || receive(context,"efgh",4) ? 200 : 0;
}

int main(void)
{
    CHECK(wd_release_target());
    CHECK(wd_release_due(WD_UPDATE_ASK,0,100));
    CHECK(wd_release_due(WD_UPDATE_AUTO,100,100+WD_CHECK_INTERVAL));
    CHECK(!wd_release_due(WD_UPDATE_ASK,100,99+WD_CHECK_INTERVAL));
    CHECK(!wd_release_due(WD_UPDATE_MANUAL,0,100));
    CHECK(wd_release_redirect(WD_RELEASES_URL "download/v1.2.3/WallpaperDesk.files",true));
    CHECK(!wd_release_redirect(WD_RELEASES_URL "download/v1.2.3/WallpaperDesk.files",false));
    CHECK(!wd_release_redirect(WD_RELEASES_URL "download/v1.2.3/../WallpaperDesk.files",true));
    CHECK(!wd_release_redirect(WD_RELEASES_URL "download/v1.2.3/WallpaperDesk.files#fragment",true));
    CHECK(!wd_release_redirect("https://github.com.evil.invalid/download/v1.2.3/WallpaperDesk.files",true));
    CHECK(!wd_release_redirect("https://release-assets.githubusercontent.com/github-production-release-asset/42/x",false));
    CHECK(!wd_release_redirect("https://release-assets.githubusercontent.com/github-production-release-asset/1516835790/../x",false));
    CHECK(wd_release_redirect("https://release-assets.githubusercontent.com/github-production-release-asset/1516835790/a0-5d?signature=abcd",false));
    char temp[]="/tmp/wallpaperdesk-release-XXXXXX";
    CHECK(mkdtemp(temp) && !setenv("XDG_DATA_HOME",temp,1));
    WdUserPrefs prefs=wd_user_read();
    CHECK(prefs.mode==WD_UPDATE_ASK && !prefs.checked && prefs.fade_ms==5000 &&
          prefs.sync_hidden && prefs.auto_pause && prefs.volume==0);
    prefs=(WdUserPrefs){.mode=WD_UPDATE_MANUAL,.checked=2900000000,.volume=53,.unload_seconds=1,
                        .fade_ms=1200,.sync_hidden=false,.auto_pause=true};
    CHECK(wd_user_write(&prefs));
    prefs=wd_user_read();
    CHECK(prefs.mode==WD_UPDATE_MANUAL && prefs.checked==2900000000 && prefs.volume==53 &&
          prefs.unload_seconds==1 && prefs.fade_ms==1200 && !prefs.sync_hidden && prefs.auto_pause);
    char *args[]={"wallpaperdesk","--gui","--verbose","--volume","0","--sync-hidden","on",
                  "--no-auto-pause","--","--fade-ms","0"};
    WdOptions options={.sync_hidden=true};
    wd_user_apply(&prefs,&options,sizeof(args)/sizeof(*args),args);
    CHECK(options.sync_hidden && !options.auto_pause && options.volume==0 && options.fade_ms==1200 &&
          options.unload_seconds==1 && wd_user_read().volume==53);
    char *directory=wd_folder("Settings"),*path=wd_child_path(directory,"preferences");
    CHECK(directory && path);
    int config=open(path,O_WRONLY|O_TRUNC);
    CHECK(config>=0 && write(config,"WallpaperDesk/1 1",17)==17 && !close(config));
    CHECK(wd_user_read().mode==WD_UPDATE_ASK && wd_user_read().fade_ms==5000);
    CHECK(!unlink(path) && !rmdir(directory));
    free(directory);
    free(path);
    WdRelease job={};
    redirect=false;
    wd_release_run(&job,WD_RELEASE_CHECK);
    CHECK(job.state==WD_RELEASE_OFFLINE && requests==1 && !downloads);
    redirect=true;
    trusted=false;
    wd_release_run(&job,WD_RELEASE_CHECK);
    CHECK(job.state==WD_RELEASE_INVALID && !job.path);
    trusted=true;
    missing=true;
    wd_release_run(&job,WD_RELEASE_CHECK);
    CHECK(job.state==WD_RELEASE_INVALID && !downloads);
    missing=false;
    version=WD_VERSION;
    wd_release_run(&job,WD_RELEASE_CHECK);
    CHECK(job.state==WD_RELEASE_CURRENT && !downloads);
    version="10.1.0";
    wd_release_run(&job,WD_RELEASE_GET);
    CHECK(job.state==WD_RELEASE_OFFER && !downloads);
    // The catalog changed after confirmation. A second offer is mandatory.
    version="10.2.0";
    wd_release_run(&job,WD_RELEASE_GET);
    CHECK(job.state==WD_RELEASE_OFFER && !downloads);
    partial=true;
    wd_release_run(&job,WD_RELEASE_GET);
    CHECK(job.state==WD_RELEASE_MISMATCH && !job.path);
    partial=false;
    corrupt=true;
    wd_release_run(&job,WD_RELEASE_CHECK);
    wd_release_run(&job,WD_RELEASE_GET);
    CHECK(job.state==WD_RELEASE_MISMATCH && !job.path);
    corrupt=false;
    wd_release_run(&job,WD_RELEASE_CHECK);
    wd_release_run(&job,WD_RELEASE_GET);
    CHECK(job.state==WD_RELEASE_READY && job.path && job.received==8 && downloads==3);
    unsigned before=requests;
    wd_release_run(&job,WD_RELEASE_VERIFY);
    CHECK(job.state==WD_RELEASE_VERIFIED && requests==before);
    wd_release_run(&job,WD_RELEASE_CHECK);
    wd_release_run(&job,WD_RELEASE_GET);
    CHECK(job.state==WD_RELEASE_READY && job.path && downloads==3);
    int fd=open(job.path,O_WRONLY);
    CHECK(fd>=0 && write(fd,"xxxx",4)==4 && !close(fd));
    wd_release_run(&job,WD_RELEASE_VERIFY);
    CHECK(job.state==WD_RELEASE_MISMATCH && unlink(job.path)==0);
    wd_release_run(&job,WD_RELEASE_CHECK);
    wd_release_run(&job,WD_RELEASE_GET);
    CHECK(job.state==WD_RELEASE_READY && job.path && downloads==4);
    wd_release_clear(&job,true);
    before=requests;
    job.cancel=true;
    wd_release_run(&job,WD_RELEASE_CHECK);
    CHECK(job.state==WD_RELEASE_CANCELLED && requests==before);
    char *parent=wd_child_path(temp,"WallpaperDesk"),*folder=wd_child_path(parent,"Updates");
    CHECK(folder && !rmdir(folder) && !rmdir(parent) && !rmdir(temp));
    free(folder);
    free(parent);
    puts("Consent, changed offer, redirects, partial transfer, cache, late modification and cancellation OK");
    return 0;
}
