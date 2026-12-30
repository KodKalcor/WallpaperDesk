#include "album.h"
#include "files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"%d: %s\n",__LINE__,#test); return 1; } } while (0)

static bool sample(const char *file)
{
    FILE *p=fopen(file,"wb");
    return p && fputs("test",p)>=0 && !fclose(p);
}

int main(void)
{
    char dir[]="/tmp/wd-album-XXXXXX";
    CHECK(mkdtemp(dir) && !chdir(dir));
    char *real=realpath(".",nullptr);
    CHECK(real);
    size_t n=strlen(real)+32;
    char *path=malloc(n);
    CHECK(path);
    snprintf(path,n,"%s/Mixed.wdlist",real);

    WdOptions a={},b={},c={};
    wd_options_init(&a);
    CHECK(a.unload_seconds==WD_UNLOAD_DEFAULT && a.fade_ms==5000 && a.sync_hidden);
    a.volume=38;
    a.unload_seconds=15;
    a.fade_ms=3200;
    a.sync_hidden=false;
    const char *files[]={"Пейзаж с луной.png","stars.mp4"};
    CHECK(sample(files[0]) && sample(files[1]));
    char *args[]={"wallpaperdesk","--unload-after","never","--","stars.mp4"};
    CHECK(!wd_options_parse(&b,5,args) && !b.unload_seconds);
    wd_plan_release(&b.plan);
    args[2]="3600";
    CHECK(!wd_options_parse(&b,5,args) && b.unload_seconds==WD_UNLOAD_MAX);
    wd_plan_release(&b.plan);
    char *timing[]={"wallpaperdesk","--fade-ms","0","--sync-hidden","off","--","stars.mp4"};
    CHECK(!wd_options_parse(&b,7,timing) && !b.fade_ms && !b.sync_hidden);
    wd_plan_release(&b.plan);
    timing[2]="10000";
    timing[4]="on";
    CHECK(!wd_options_parse(&b,7,timing) && b.fade_ms==WD_FADE_MAX && b.sync_hidden);
    wd_plan_release(&b.plan);
    timing[2]="10001";
    CHECK(wd_options_parse(&b,7,timing)==2);
    timing[2]="5000";
    timing[4]="true";
    CHECK(wd_options_parse(&b,7,timing)==2);
    CHECK(album_append(&a,files,2));
    CHECK(!a.video[0] && a.video[1] && a.plan.deck.count==2);
    CHECK(album_edit(&a,0,"5","07:00",WD_CONTAIN));
    CHECK(!album_edit(&a,1,"99999","07:00",WD_COVER));
    CHECK(album_edit(&a,1,"0","07:00",WD_CENTER));
    CHECK(album_order(&a,WD_DAILY) && a.plan.deck.steps[1].minute==720);
    CHECK(album_repeat(&a,1) && a.plan.deck.steps[2].minute==721);
    CHECK(album_move(&a,1,-1) && !album_move(&a,0,-1));
    CHECK(a.video[0] && !a.video[1] && a.video[2]);
    CHECK(album_remove(&a,2));
    CHECK(album_copy(&b,&a) && b.volume==38 && b.unload_seconds==15 && b.plan.paths[0]!=a.plan.paths[0]);
    CHECK(b.fade_ms==3200 && !b.sync_hidden);
    CHECK(album_save(&b,path));
    CHECK(album_edit(&b,1,"5","12:00",WD_CONTAIN) && !album_save(&b,path));
    CHECK(album_open(&c,path) && c.plan.deck.count==2 && c.plan.mode==WD_DAILY);
    CHECK(c.video[0] && c.plan.deck.steps[1].minute==0);
    CHECK(!strcmp(c.plan.paths[1],a.plan.paths[1]));
    CHECK(album_remove(&a,0) && !a.video[0] && a.plan.deck.steps[0].asset==1);
    CHECK(mobile_export(&c,path));
    CHECK(mobile_import(&a,path,"/folder-missing",real));
    CHECK(a.plan.deck.count==2 && a.volume==38 && a.unload_seconds==15 && a.video[0]);
    for (int preset=WD_PRESET_THEME;preset<WD_PRESET_COUNT;preset++) {
        CHECK(album_order(&a,preset) && album_copy(&b,&a) && wd_plan_preset(&b.plan)==preset);
        CHECK(album_save(&b,path) && album_open(&c,path) && wd_plan_preset(&c.plan)==preset);
        CHECK(mobile_export(&c,path) && mobile_import(&a,path,"/folder-missing",real));
        CHECK(wd_plan_preset(&a.plan)==preset && a.plan.deck.count==2);
    }
    CHECK(!album_order(&a,WD_PRESET_COUNT) && album_order(&a,WD_LOOP) && a.plan.trigger==WD_TIMED);
    CHECK(album_remove(&a,0));
    FILE *invalid=fopen(path,"wb");
    CHECK(invalid && fputs("WallpaperDesk/1\tloop\n4\t12:00\tcover\t../../hidden.png\n",invalid)>=0);
    CHECK(!fclose(invalid) && !mobile_import(&a,path,real,real));
    CHECK(a.plan.deck.count==1 && a.volume==38);
    CHECK(!symlink("stars.mp4","hidden.png"));
    CHECK(!mobile_import(&a,path,real,nullptr) && !unlink("hidden.png"));
    free(real);
    CHECK(!unlink(files[1]) && !album_append(&a,files,2) && a.plan.deck.count==1);
    CHECK(!album_open(&a,path) && a.plan.deck.count==1);
    CHECK(!unlink(files[0]) && !unlink(path));
    free(path);
    CHECK(!chdir("/") && !rmdir(dir));
    wd_plan_release(&a.plan);
    wd_plan_release(&b.plan);
    wd_plan_release(&c.plan);
    puts("Editable playlist, atomic save and snapshots OK");
    return 0;
}
