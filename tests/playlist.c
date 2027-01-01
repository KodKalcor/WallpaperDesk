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
    WdSequence order={.mode=WD_LOOP,.count=2};
    CHECK(wd_timer_overrun(&t,&order,98000)==3000);
    CHECK(!wd_timer_due(&t,98000,false) && wd_timer_overrun(&t,&order,100000)==3000);
    CHECK(wd_timer_due(&t,100000,true) && t.deadline==97000);
    order.mode=WD_DAILY;
    CHECK(!wd_timer_overrun(&t,&order,100000));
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
    CHECK(wd_preroll_budget(0,35)==WD_PREROLL_MS);
    CHECK(wd_preroll_budget(0,900)==1500);
    CHECK(wd_preroll_budget(9900,UINT64_MAX)==2500);
    unsigned reserve=2500;
    for (int i=0;i<80;i++) {
        unsigned next=wd_preroll_budget(reserve,100);
        CHECK(next>=WD_PREROLL_MS && next<=reserve);
        reserve=next;
    }
    CHECK(reserve==WD_PREROLL_MS);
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
    wd_blend_plan(&mix,5000,10000,5750,4250);
    wd_blend_allow_late(&mix,9910,false);
    CHECK(wd_blend_start(&mix,9910) && mix.span==1000);
    wd_blend_allow_late(&mix,10700,true);
    CHECK(wd_blend_weight(&mix,10410)==WD_UNITY/2 && mix.end.deadline==10910);
    wd_blend_plan(&mix,500,10000,500,0);
    wd_timer_due(&mix.end,400,false);
    wd_blend_allow_late(&mix,420,false);
    CHECK(!mix.end.running && wd_timer_left(&mix.end,800)==500);
    // A prepared player needs a seek only when the scheduled callback
    // missed more than one low-rate frame and most of the fade remains.
    wd_blend_plan(&mix,2000,6000,3000,4000);
    CHECK(!wd_blend_lag(&mix,4999,4000) && !wd_blend_lag(&mix,5000,4000));
    CHECK(!wd_blend_lag(&mix,5067,4900) && wd_blend_lag(&mix,5068,5000)==68);
    CHECK(!wd_blend_lag(&mix,5100,0) && !wd_blend_lag(&mix,5100,5001));
    CHECK(wd_blend_lag(&mix,5500,4800)==500 && !wd_blend_lag(&mix,5501,4800));
    CHECK(!wd_blend_lag(&mix,7000,4800) && !wd_blend_lag(&mix,UINT64_MAX,4800));
    CHECK(!wd_timer_due(&mix.end,5200,false) && !wd_blend_lag(&mix,5210,4700));
    CHECK(!wd_timer_due(&mix.end,6200,true) && wd_blend_lag(&mix,6210,4700)==210);
    mix.started=true;
    CHECK(!wd_blend_lag(&mix,6220,4700));
    wd_blend_plan(&mix,2000,5000,20,1);
    CHECK(!wd_blend_lag(&mix,10,1));
    wd_blend_plan(&mix,2000,5000,3000,4000);
    wd_blend_limit(&mix,800);
    CHECK(!wd_blend_lag(&mix,5100,4800) && wd_blend_lag(&mix,6700,4800)==100);
    CHECK(!wd_blend_lag(&mix,6701,4800));
    WdHidden gap={};
    wd_hidden_clock(&gap,100,true);
    wd_hidden_clock(&gap,800,true);
    wd_hidden_clock(&gap,900,false);
    wd_hidden_clock(&gap,60000,false);
    wd_hidden_clock(&gap,60100,true);
    wd_hidden_clock(&gap,60300,false);
    CHECK(gap.elapsed==1000 && !gap.running);
    CHECK(wd_media_after(7200,6000,8000)==5200 && wd_media_after(0,9000,0)==0);
    CHECK(wd_media_after(UINT64_MAX-2,UINT64_MAX-3,UINT64_MAX)==UINT64_MAX-5);
    WdMoment moment;
    WdStep scenes[]={{1,0,1438,WD_COVER},{2,0,0,WD_COVER},{3,6,800,WD_COVER}};
    uint64_t lengths[]={12000,14000,0};
    CHECK(wd_sequence(&s,3,WD_LOOP,1,0));
    CHECK(wd_follow(&moment,scenes,lengths,&s,2000,10000,5000,5000,0));
    CHECK(moment.position_ms==7000 && moment.incoming<0 && moment.left==5000);
    CHECK(wd_follow(&moment,scenes,lengths,&s,2000,10000,7500,5000,0));
    CHECK(moment.position_ms==9500 && moment.incoming==1 && moment.intro_ms==2500 && moment.left==2500);
    CHECK(wd_follow(&moment,scenes,lengths,&s,2000,10000,10600,5000,0));
    CHECK(wd_current(&moment.at)==1 && moment.position_ms==5600 && moment.left==8400);
    CHECK(wd_follow(&moment,scenes,lengths,&s,2000,10000,19000,5000,0));
    CHECK(wd_current(&moment.at)==2 && !moment.position_ms && moment.left==3000);
    CHECK(wd_follow(&moment,scenes,lengths,&s,2000,10000,19001+21000ULL*1000000000,5000,0));
    CHECK(moment.incoming==0 && moment.intro_ms==1 && moment.span==3000 && moment.left==2999);
    CHECK(wd_follow(&moment,scenes,lengths,&s,2000,10000,10040,0,0));
    CHECK(wd_current(&moment.at)==1 && moment.position_ms==40 && moment.left==13960);
    CHECK(wd_sequence(&s,2,WD_ONCE,1,0));
    CHECK(wd_follow(&moment,scenes,lengths,&s,2000,10000,35000,5000,0));
    CHECK(wd_current(&moment.at)==1 && moment.position_ms==2000 && moment.ended && moment.incoming<0);
    CHECK(wd_sequence(&s,3,WD_DAILY,0,0));
    CHECK(wd_follow(&moment,scenes,lengths,&s,4000,8000,7000,5000,WD_DAY-1000));
    CHECK(moment.position_ms==11000 && moment.incoming==1 && moment.intro_ms==4000);
    CHECK(wd_follow(&moment,scenes,lengths,&s,4000,8000,9500,5000,1500));
    CHECK(wd_current(&moment.at)==1 && moment.position_ms==6500 && moment.left==800*60000-1500);
    // Compare one long jump with an independent sequence of short jumps,
    // including multiple reshuffles and natural video loops.
    for (unsigned mode=WD_LOOP;mode<=WD_SHUFFLE;mode++) {
        for (unsigned seed=0;seed<71;seed++) {
            CHECK(wd_sequence(&s,3,(WdOrder)mode,seed,0));
            WdMoment small={.at=s,.position_ms=387,.left=11613};
            uint64_t total=0;
            unsigned fade=(seed*177)%10001;
            for (unsigned k=0;k<200;k++) {
                unsigned delta=(k*191+seed*157)%13456;
                CHECK(wd_follow(&small,scenes,lengths,&small.at,small.position_ms,small.left,delta,fade,0));
                total+=delta;
            }
            CHECK(wd_follow(&moment,scenes,lengths,&s,387,11613,total,fade,0));
            CHECK(moment.at.seed==small.at.seed && wd_current(&moment.at)==wd_current(&small.at) &&
                  moment.left==small.left && moment.position_ms==small.position_ms &&
                  moment.incoming==small.incoming && moment.intro_ms==small.intro_ms);
        }
    }
    puts("playlist OK");
    return 0;
}
