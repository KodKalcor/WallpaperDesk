#include "core.h"
#include <stdio.h>
#include <limits.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s\n",__FILE__,__LINE__,#test); return 1; } } while (0)

static int point(unsigned *seed,int limit)
{
    *seed=*seed*1664525u+1013904223u;
    return (int)((*seed>>8)%(unsigned)limit);
}

static bool pixels(const WdRect *r,unsigned count,WdRect a)
{
    for (int y=a.y+2;y<a.y+a.h-2;y++) {
        for (int x=a.x+2;x<a.x+a.w-2;x++) {
            unsigned i=0;
            for (;i<count;i++) {
                if (r[i].x<=x && x<r[i].x+r[i].w && r[i].y<=y && y<r[i].y+r[i].h) break;
            }
            if (i==count) return false;
        }
    }
    return true;
}

static int coverage(void)
{
    WdRect a={-1920,-217,1920,1040};
    WdRect r[WD_MAX_OCCLUDERS]={{-1918,-215,958,1036},{-960,-217,960,1040}};
    CHECK(wd_covers_many(r,2,a));
    CHECK(!wd_covers_many(r,1,a) && !wd_covers_many(r,2,(WdRect){0,0,1920,1040}));
    CHECK(!wd_covers_many(nullptr,2,a) && !wd_covers_many(r,0,a));
    CHECK(!wd_covers_many(r,WD_MAX_OCCLUDERS+1,a));
    r[0].w--; // one visible column
    CHECK(!wd_covers_many(r,2,a));
    r[0].w+=2;
    r[0].h=518;
    r[2]=(WdRect){-1920,303,960,520};
    r[1].h=510;
    r[3]=(WdRect){-1000,293,1000,530};
    CHECK(wd_covers_many(r,4,a));
    r[2].y++;
    CHECK(!wd_covers_many(r,4,a));
    r[4]=(WdRect){-1920,303,920,1};
    CHECK(wd_covers_many(r,5,a));
    for (int i=0;i<WD_MAX_OCCLUDERS;i++) r[i]=(WdRect){i*15-1920,-217,15,1040};
    CHECK(wd_covers_many(r,WD_MAX_OCCLUDERS,a));
    r[66].w--;
    CHECK(!wd_covers_many(r,WD_MAX_OCCLUDERS,a));
    r[0]=(WdRect){INT_MIN,INT_MAX-1,16,16};
    r[1]=(WdRect){INT_MIN+16,INT_MAX-1,16,16};
    CHECK(wd_covers_many(r,2,(WdRect){INT_MIN,INT_MAX-1,32,16}));
    CHECK(!wd_covers_many(r,2,(WdRect){INT_MAX,INT_MAX-1,32,16}));
    unsigned seed=1,full=0;
    for (int k=0;k<20000;k++) {
        unsigned n=(unsigned)point(&seed,18);
        WdRect small={-7,-3,13,11};
        for (unsigned i=0;i<n;i++) {
            r[i].x=point(&seed,19)-14;
            r[i].y=point(&seed,16)-9;
            r[i].w=point(&seed,18)-1;
            r[i].h=point(&seed,15)-1;
        }
        bool expected=pixels(r,n,small);
        CHECK(wd_covers_many(r,n,small)==expected);
        full+=expected;
    }
    CHECK(full>1000 && full<19000);
    return 0;
}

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
    WdRect panels[]={left,right,{1920,-420,1080,1920}};
    WdRect canvas=wd_layout_bounds(panels,2);
    CHECK(canvas.x==-1920 && canvas.y==0 && canvas.w==3840 && canvas.h==1080);
    WdBlit a1=wd_viewport(4096,2160,WD_COVER,canvas,left);
    WdBlit b1=wd_viewport(4096,2160,WD_COVER,canvas,right);
    CHECK(a1.source.w==2048 && a1.source.x==0 && a1.source.y==504);
    CHECK(b1.source.x==2048 && b1.source.y==504 && b1.source.h==1152);
    CHECK(a1.target.x==0 && b1.target.x==0 && b1.target.w==1920);
    WdBlit small=wd_viewport(320,180,WD_CENTER,canvas,right);
    CHECK(small.source.x==160 && small.source.w==160 && small.target.y==450);
    WdRect world=wd_layout_bounds(panels,3);
    CHECK(world.x==-1920 && world.y==-420 && world.w==4920 && world.h==1920);
    CHECK(!wd_viewport(320,180,WD_CENTER,world,panels[2]).target.w);
    CHECK(!wd_viewport(320,180,WD_CONTAIN,canvas,panels[2]).target.w);
    CHECK(!wd_layout_bounds(nullptr,1).w && !wd_layout_bounds(panels,0).w && !wd_layout_bounds(panels,9).w);
    WdRect overflow[]={{INT_MIN,0,1,1},{0,0,1,1},{INT_MAX,0,1,1}};
    CHECK(!wd_layout_bounds(overflow,2).w && !wd_layout_bounds(overflow+2,1).w);
    WdRect clip={11,31,91,47};
    for (unsigned angle=0;angle<360;angle+=90) {
        WdRect native=wd_unrotate(512,256,clip,angle);
        WdRect back=wd_unrotate(angle%180 ? 256 : 512,angle%180 ? 512 : 256,native,(360-angle)%360);
        CHECK(back.x==11 && back.y==31 && back.w==91 && back.h==47);
    }
    CHECK(wd_unrotate(512,256,clip,90).y==154);
    CHECK(!wd_unrotate(512,256,clip,45).w);
    for (int w=1;w<=8192;w+=11) {
        WdBlit l=wd_viewport(w,999,WD_STRETCH,canvas,left);
        WdBlit r1=wd_viewport(w,999,WD_STRETCH,canvas,right);
        CHECK(l.source.x==0 && r1.source.x+r1.source.w==w);
        CHECK(l.source.w>0 && r1.source.w>0 && (w==1 || l.source.w==r1.source.x));
        for (int f=0;f<WD_FIT_COUNT;f++) for (int k=0;k<3;k++) {
            WdBlit part=wd_viewport(w,999,(WdFit)f,world,panels[k]);
            WdRect s=part.source,t=part.target;
            CHECK(s.x>=0 && s.y>=0 && s.x+s.w<=w && s.y+s.h<=999);
            CHECK(t.x>=0 && t.y>=0 && t.x+t.w<=panels[k].w && t.y+t.h<=panels[k].h);
            CHECK((s.w>0 && s.h>0)==(t.w>0 && t.h>0));
        }
    }
    CHECK(wd_covers(left,left) && !wd_covers(right,left));
    CHECK(wd_covers((WdRect){-1919,1,1918,1079},left));
    CHECK(!wd_covers((WdRect){0,0,960,1080},right));
    CHECK(coverage()==0);
    WdFacts rule={.assigned=true,.online=true,.kind=WD_VIDEO,.prefs=wd_defaults(),
                  .rule=WD_RULE_CONTINUE,.covered=true};
    CHECK(wd_decide(&rule,99,5).action==WD_RUN && !wd_decide(&rule,99,5).deadline);
    rule.manual=WD_PAUSE;
    CHECK(wd_decide(&rule,99,0).reason==WD_MANUAL);
    rule.locked=true;
    CHECK(wd_decide(&rule,99,0).reason==WD_SESSION);
    rule.locked=false;
    rule.manual=WD_AUTO;
    rule.battery=true;
    CHECK(wd_decide(&rule,99,0).reason==WD_POWER);
    rule.battery=false;
    rule.prefs.preset=WD_GAME;
    rule.fullscreen=true;
    CHECK(wd_decide(&rule,99,0).reason==WD_GAME_ACTIVE);
    rule.fullscreen=false;
    rule.rule=WD_RULE_MUTE;
    CHECK(wd_decide(&rule,99,0).reason==WD_COVERED);
    rule.covered=false;
    CHECK(wd_decide(&rule,99,0).action==WD_RUN);
    rule.rule=WD_RULE_PAUSE;
    CHECK(wd_decide(&rule,99,0).reason==WD_APPLICATION);
    CHECK(wd_decide(&rule,99,0).deadline==30099 && wd_decide(&rule,30099,30099).action==WD_RELEASE);
    rule.kind=WD_PHOTO;
    CHECK(wd_decide(&rule,30099,30099).action==WD_HOLD && !wd_decide(&rule,30099,30099).deadline);
    rule.rule=WD_RULE_UNLOAD;
    CHECK(wd_decide(&rule,100,0).action==WD_RELEASE && wd_decide(&rule,100,0).reason==WD_APPLICATION);

    WdFacts f = {.assigned=true,.online=true,.kind=WD_VIDEO,.prefs=wd_defaults()};
    CHECK(wd_decide(&f,0,0).action == WD_RUN);
    f.covered=true;
    WdDecision a = wd_decide(&f,42,0);
    CHECK(a.action == WD_HOLD && a.deadline == 30042);
    CHECK(wd_decide(&f,30041,a.deadline).action == WD_HOLD);
    CHECK(wd_decide(&f,30042,a.deadline).action == WD_RELEASE);
    CHECK(wd_decide(&f,30043,a.deadline).action == WD_RELEASE);
    CHECK(f.prefs.unload_seconds==30);
    f.prefs.unload_seconds=1;
    a=wd_decide(&f,42,0);
    CHECK(a.action==WD_HOLD && a.deadline==1042);
    CHECK(wd_decide(&f,1042,a.deadline).action==WD_RELEASE);
    f.manual=WD_PAUSE;
    CHECK(wd_decide(&f,1042,a.deadline).reason==WD_MANUAL && !wd_decide(&f,1042,a.deadline).deadline);
    f.manual=WD_AUTO;
    f.prefs.unload_seconds=3600;
    CHECK(wd_decide(&f,42,0).deadline==3600042);
    f.prefs.unload_seconds=0;
    CHECK(wd_decide(&f,4000042,a.deadline).action==WD_HOLD && !wd_decide(&f,4000042,a.deadline).deadline);
    f.prefs.preset=WD_ECO;
    CHECK(wd_decide(&f,42,0).action==WD_RELEASE);
    f.prefs.preset=WD_BALANCE;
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
        WdCadence clock={};
        for (int i=0;i<600;i++)
            count+=wd_frame_due((int64_t)i*10000000/60,caps[j],&clock);
        CHECK(count == caps[j]*10);
        // One hour of millisecond-rounded PTS at the configured cap. No
        // periodic drop may accumulate at a fractional 100 ns duration.
        clock=(WdCadence){};
        for (int64_t i=0;i<3600*caps[j];i++) {
            int64_t pts=((i*1000+caps[j]/2)/caps[j])*10000;
            CHECK(wd_frame_due(pts,caps[j],&clock));
        }
        clock=(WdCadence){};
        count=0;
        for (int64_t i=0;i<6000;i++)
            count+=wd_frame_due(((i*1000+30)/60)*10000,caps[j],&clock);
        CHECK(count==caps[j]*100);
    }
    WdCadence clock={};
    CHECK(!wd_frame_due(-1,30,&clock) && !wd_frame_due(INT64_MAX,24,&clock));
    CHECK(!wd_frame_due(0,29,&clock) && !wd_frame_due(0,30,nullptr));
    CHECK(wd_frame_due(915553,30,&clock) && !wd_frame_due(915554,30,&clock));
    CHECK(wd_frame_due(915555,60,&clock) && !wd_frame_due(915556,60,&clock));
    clock=(WdCadence){};
    for (int64_t i=0;i<18000;i++) CHECK(wd_frame_due(i*10010000/30,30,&clock));
    int16_t input[]={INT16_MIN,-12000,0,12000,INT16_MAX},output[5]={};
    wd_pcm_gain(output,input,5,25);
    CHECK(output[0]==-8192 && output[1]==-3000 && !output[2] && output[3]==3000 && output[4]==8191);
    wd_pcm_gain(output,input,5,100);
    for (int i=0;i<5;i++) CHECK(output[i]==input[i]);
    wd_pcm_gain(output,input,5,0);
    for (int i=0;i<5;i++) CHECK(!output[i]);
    CHECK(!wd_defaults().sound && wd_defaults().volume==25 && wd_defaults().speaker==0);
    CHECK(wd_weight(0,0)==WD_UNITY && wd_weight(5000,5000)==WD_UNITY);
    CHECK(wd_weight(2500,5000)==WD_UNITY/2 && wd_weight(0,5000)==0);
    int16_t pcm[960],up[960],down[960];
    for (unsigned i=0;i<960;i++) pcm[i]=(i&1) ? -32000 : 32000;
    for (unsigned i=0;i<500;i++) {
        unsigned begin=wd_weight(i,500),end=wd_weight(i+1,500);
        wd_pcm_ramp(up,pcm,480,2,63,begin,end);
        wd_pcm_ramp(down,pcm,480,2,63,WD_UNITY-begin,WD_UNITY-end);
        for (unsigned j=0;j<960;j+=2) {
            CHECK(up[j]==-up[j+1] && down[j]==-down[j+1]);
            CHECK(up[j]+down[j]>=20159 && up[j]+down[j]<=20160);
            if (j) CHECK(up[j]>=up[j-2] && down[j]<=down[j-2]);
        }
        if (i==250) CHECK(up[0]==10080 && down[0]==10080);
    }
    wd_pcm_ramp(output,input,5,1,100,WD_UNITY,WD_UNITY);
    for (int i=0;i<5;i++) CHECK(output[i]==input[i]);
    wd_pcm_ramp(output,input,5,1,100,0,0);
    for (int i=0;i<5;i++) CHECK(!output[i]);
    puts("geometry, policy, timing and PCM volume OK");
    return 0;
}
