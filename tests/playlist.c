#include "playlist.h"
#include <stdio.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s\n",__FILE__,__LINE__,#test); return 1; } } while (0)
#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    WdSequence s={},again={};
    CHECK(wd_current(&s)==-1 && !wd_advance(&s,1));
    CHECK(!wd_sequence(&s,0,WD_LOOP,1,0) && !wd_sequence(&s,WD_STEPS+1,WD_LOOP,0,0));
    CHECK(!wd_sequence(&s,3,WD_LOOP,1,3));
    CHECK(wd_sequence(&s,3,WD_LOOP,1,-1));
    CHECK(wd_current(&s)==0 && wd_advance(&s,-1) && wd_current(&s)==2);
    CHECK(wd_advance(&s,1) && wd_current(&s)==0);
    CHECK(wd_sequence(&s,3,WD_ONCE,1,1) && wd_current(&s)==1);
    CHECK(wd_advance(&s,1) && wd_current(&s)==2 && !wd_advance(&s,1) && wd_current(&s)==2);
    CHECK(!wd_advance(&s,0));
    for (int n=1;n<=WD_STEPS;n++) {
        CHECK(wd_sequence(&s,n,WD_SHUFFLE,(uint32_t)(n*123456),-1));
        for (int cycle=0;cycle<16;cycle++) {
            bool seen[WD_STEPS]={};
            for (int j=0;j<n;j++) {
                int i=wd_current(&s);
                CHECK(i>=0 && i<n && !seen[i]);
                seen[i]=true;
                if (j==n/2) {
                    CHECK(wd_sequence(&again,n,WD_SHUFFLE,s.seed,i));
                    CHECK(again.cursor==s.cursor && wd_current(&again)==i);
                    CHECK(wd_advance(&again,1));
                }
                CHECK(wd_advance(&s,1));
                CHECK(n==1 || wd_current(&s)!=i);
                if (j==n/2) CHECK(wd_current(&s)==wd_current(&again));
            }
        }
    }
    WdTimer t;
    wd_timer_set(&t,10000);
    CHECK(!wd_timer_due(&t,1000,true) && t.deadline==11000);
    CHECK(!wd_timer_due(&t,8000,false) && t.left==3000 && !t.running);
    CHECK(!wd_timer_due(&t,90000,false) && t.left==3000);
    CHECK(!wd_timer_due(&t,92000,true) && t.deadline==95000);
    CHECK(wd_timer_due(&t,96000,true) && wd_timer_left(&t,96000)==0);
    CHECK(!wd_timer_due(&t,98000,false) && wd_timer_due(&t,100000,true));
    wd_timer_set(&t,2);
    CHECK(!wd_timer_due(&t,UINT64_MAX-1,true) && t.deadline==UINT64_MAX);
    CHECK(wd_step_ms(8,true,3500)==8000 && wd_step_ms(0,true,3555)==3555);
    CHECK(wd_step_ms(0,false,3500)==60000 && wd_step_ms(86401,false,0)==0);
    WdStep list[]={{4,30,1200,WD_COVER},{2,0,420,WD_CENTER},{1,90,600,WD_CONTAIN}};
    CHECK(wd_steps_valid(list,3,WD_DAILY));
    unsigned until;
    CHECK(wd_schedule(list,3,0,&until)==0 && until==420*60000u);
    CHECK(wd_schedule(list,3,420*60000u,&until)==1 && until==180*60000u);
    CHECK(wd_schedule(list,3,600*60000u-1,&until)==1 && until==1);
    CHECK(wd_schedule(list,3,71999999u,&until)==2 && until==1);
    CHECK(wd_schedule(list,3,WD_DAY-1,&until)==0 && until==420*60000u+1);
    CHECK(wd_schedule(list,3,WD_DAY,&until)==-1);
    list[1].minute=600;
    CHECK(!wd_steps_valid(list,3,WD_DAILY) && wd_steps_valid(list,3,WD_LOOP));
    list[1].minute=1440;
    CHECK(!wd_steps_valid(list,3,WD_LOOP));
    CHECK(wd_schedule(list,3,1000,&until)==-1);
    CHECK(wd_fade_span(5000,10000,10000)==5000);
    CHECK(wd_fade_span(5000,12000,4000)==2000 && wd_fade_span(5000,1201,6000)==600);
    CHECK(!wd_fade_span(0,10000,10000) && !wd_fade_lead(0,10000));
    CHECK(wd_fade_span(99999,WD_DAY,WD_DAY)==WD_FADE_MAX);
    WdBlend mix;
    wd_blend_plan(&mix,5000,10000,5750,4250);
    CHECK(wd_blend_wait(&mix,4250)==750 && !wd_blend_start(&mix,4999));
    CHECK(!wd_blend_weight(&mix,4999) && wd_blend_start(&mix,5000));
    CHECK(!wd_blend_start(&mix,5001) && wd_blend_weight(&mix,7500)==WD_UNITY/2);
    CHECK(!wd_timer_due(&mix.end,7500,false) && wd_blend_wait(&mix,7800)==-1);
    CHECK(wd_blend_weight(&mix,17500)==WD_UNITY/2);
    CHECK(!wd_timer_due(&mix.end,17500,true) && wd_blend_wait(&mix,17500)==2500);
    CHECK(wd_blend_weight(&mix,20000)==WD_UNITY && wd_blend_wait(&mix,21000)==0);
    wd_blend_plan(&mix,5000,12000,5750,1000);
    wd_blend_limit(&mix,4000);
    CHECK(wd_blend_wait(&mix,1000)==3750 && !wd_blend_start(&mix,4000));
    CHECK(wd_blend_start(&mix,4900) && mix.span==1850);
    wd_blend_plan(&mix,5000,300,150,1000);
    CHECK(wd_blend_start(&mix,5000) && mix.span==150);
    puts("playlist OK");
    return 0;
}
