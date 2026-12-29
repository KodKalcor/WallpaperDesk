#include "plan.h"
#include <stdio.h>
#include <string.h>
#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s\n",__FILE__,__LINE__,#test); return 1; } } while (0)
#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    WdPlan p={};
    char schedule[]="\xef\xbb\xbf# local\r\nWallpaperDesk/1\tdaily\r\n"
                    "0\t17:05\tcover\tГорное озеро.png\r\n9\t08:00\tcontain\t- morning.mp4\n";
    CHECK(wd_plan_parse(&p,schedule));
    CHECK(p.mode==WD_DAILY && p.deck.count==2 && !strcmp(p.paths[1],"- morning.mp4"));
    CHECK(p.deck.steps[0].minute==1025 && p.deck.steps[1].seconds==9);
    CHECK(wd_deck_start(&p.deck,p.mode,0,-1,0)==0);
    wd_plan_release(&p);
    char appearance[]="WallpaperDesk/1\tloop\n# WallpaperDesk:theme\n0\t00:00\tcover\tdawn.png";
    char session[]="WallpaperDesk/1\tloop\n# WallpaperDesk:signin\n0\t00:00\tcover\tlake.png";
    CHECK(wd_plan_parse(&p,appearance) && p.trigger==WD_ON_THEME);
    CHECK(wd_plan_preset(&p)==WD_PRESET_THEME && !strcmp(wd_trigger_line(p.trigger),"# WallpaperDesk:theme\n"));
    wd_plan_release(&p);
    CHECK(p.trigger==WD_TIMED && wd_plan_parse(&p,session) && p.trigger==WD_ON_SIGNIN);
    CHECK(wd_plan_preset(&p)==WD_PRESET_SIGNIN && !strcmp(wd_trigger_line(p.trigger),"# WallpaperDesk:signin\n"));
    CHECK(!wd_plan_choose(&p,WD_PRESET_COUNT) && !wd_plan_choose(&p,-1) && p.trigger==WD_ON_SIGNIN);
    CHECK(wd_plan_choose(&p,WD_PRESET_THEME) && p.mode==WD_LOOP && p.trigger==WD_ON_THEME);
    CHECK(wd_plan_choose(&p,WD_DAILY) && p.mode==WD_DAILY && !*wd_trigger_line(p.trigger));
    CHECK(wd_plan_choose(&p,WD_PRESET_SIGNIN) && p.mode==WD_LOOP && p.trigger==WD_ON_SIGNIN);
    wd_plan_release(&p);
    char *cases[]={"","list","WallpaperDesk/1\tloop\n","WallpaperDesk/1\tdaily\n1\t10:00\tcover\ta\n1\t10:00\tcover\tb",
        "WallpaperDesk/1\tloop\n1\t10:00\tcover\thttps://example.invalid/file",
        "WallpaperDesk/1\tloop\n1\t10:00\twrong\ta","WallpaperDesk/1\tloop\n-1\t10:00\tcover\ta",
        "WallpaperDesk/1\tloop\n3600\t10:00\tcover\ta\tb","WallpaperDesk/1\tloop\n3600\t10:00\tcover",
        "WallpaperDesk/1\tloop\n0\t23:60\tcover\ta","WallpaperDesk/1\tloop\n0\t24:00\tcover\ta"};
    for (size_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        char line[256];
        strcpy(line,cases[i]);
        CHECK(!wd_plan_parse(&p,line) && p.deck.count==0);
    }
    CHECK(wd_decimal("9999999999999999",100)==-1 && wd_decimal("0",0)==0);
    CHECK(!wd_plan_add(&p,"\xed\xa0\x80",0,0,WD_COVER));
    CHECK(!wd_plan_add(&p,"\xf4\x90",0,0,WD_COVER));
    CHECK(!wd_plan_add(&p,"\x01",0,0,WD_COVER));
    CHECK(wd_plan_add(&p,"a & b $(cmd).png",0,0,WD_COVER));
    CHECK(!strcmp(wd_order_text(WD_LOOP),"loop") && !strcmp(wd_fit_text(WD_CENTER),"center"));
    wd_plan_release(&p);
    puts("portable playlist OK");
    return 0;
}
