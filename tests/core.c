#include "core.h"
#include <stdio.h>
#include <limits.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s\n",__FILE__,__LINE__,#test); return 1; } } while (0)
#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    WdBlit r = wd_fit(1600, 1200, 1920, 1080, WD_COVER);
    CHECK(r.source.y == 150 && r.source.h == 900 && r.target.w == 1920);
    r = wd_fit(1600, 1200, 1920, 1080, WD_CONTAIN);
    CHECK(r.target.x == 240 && r.target.w == 1440 && r.source.w == 1600);
    r = wd_fit(1600, 1200, 1920, 1080, WD_CENTER);
    CHECK(r.target.x == 160 && r.source.y == 60);
    for (int w=1; w<8192; w+=53) for (int h=1; h<8192; h+=73) {
        for (int f=0; f<WD_FIT_COUNT; f++) {
            r = wd_fit(w,h,1080,1920,(WdFit)f);
            CHECK(r.source.x >= 0 && r.source.y >= 0 && r.target.x >= 0 && r.target.y >= 0);
            CHECK(r.source.w > 0 && r.source.h > 0 && r.target.w > 0 && r.target.h > 0);
            CHECK(r.source.x+r.source.w <= w && r.source.y+r.source.h <= h);
            CHECK(r.target.x+r.target.w <= 1080 && r.target.y+r.target.h <= 1920);
        }
    }
    WdRect left = {-1920,0,1920,1080}, right = {0,0,1920,1080};
    CHECK(wd_covers(left,left) && !wd_covers(right,left));
    CHECK(wd_covers((WdRect){-1919,1,1918,1079},left));
    CHECK(!wd_covers((WdRect){0,0,960,1080},right));
    WdFacts f = {.assigned=true,.online=true,.kind=WD_VIDEO,.prefs=wd_defaults()};
    CHECK(wd_decide(&f,0,0).action == WD_RUN);
    f.covered=true;
    WdDecision a = wd_decide(&f,42,0);
    CHECK(a.action == WD_HOLD && a.deadline == 30042);
    CHECK(wd_decide(&f,30041,a.deadline).action == WD_HOLD);
    CHECK(wd_decide(&f,30042,a.deadline).action == WD_RELEASE);
    CHECK(wd_decide(&f,30043,a.deadline).action == WD_RELEASE);
    f.manual=WD_PAUSE;
    f.covered=false;
    CHECK(wd_decide(&f,30043,a.deadline).action==WD_HOLD);
    CHECK(!wd_decide(&f,30043,a.deadline).deadline);
    f.locked=true;
    CHECK(wd_decide(&f,0,0).action==WD_RELEASE);
    f.locked=false;
    f.manual=WD_AUTO;
    f.prefs.preset=WD_GAME;
    f.fullscreen=true;
    CHECK(wd_decide(&f,0,0).action==WD_RELEASE);
    f.prefs.preset=WD_ECO;
    f.kind=WD_PHOTO;
    f.battery=true;
    CHECK(wd_decide(&f,0,0).action==WD_RELEASE && wd_limit(f.prefs)==15);
    f.prefs.preset=WD_BALANCE;
    CHECK(wd_decide(&f,0,0).action==WD_RUN);
    CHECK(!wd_valid_bitmap(0,200) && !wd_valid_bitmap(9000,10));
    CHECK(!wd_valid_bitmap(UINT_MAX,UINT_MAX) && wd_valid_bitmap(4000,8000));
    int caps[] = {15,24,30,60};
    for (int j=0;j<4;j++) {
        int count=0;
        int64_t next=0;
        for (int i=0;i<600;i++)
            count+=wd_frame_due((int64_t)i*10000000/60,caps[j],&next);
        CHECK(count == caps[j]*10);
    }
    int16_t input[]={INT16_MIN,-12000,0,12000,INT16_MAX},output[5]={};
    wd_pcm_gain(output,input,5,25);
    CHECK(output[0]==-8192 && output[1]==-3000 && !output[2] && output[3]==3000 && output[4]==8191);
    wd_pcm_gain(output,input,5,100);
    for (int i=0;i<5;i++) CHECK(output[i]==input[i]);
    wd_pcm_gain(output,input,5,0);
    for (int i=0;i<5;i++) CHECK(!output[i]);
    CHECK(!wd_defaults().sound && wd_defaults().volume==25 && wd_defaults().speaker==0);
    puts("geometry, policy, timing and PCM volume OK");
    return 0;
}
