#include "deck.h"
#include <stdio.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s\n",__FILE__,__LINE__,#test); return 1; } } while (0)

// Simulated monotonic time. Alternate video and photo slides and vary both
// callback latencies. The next deadline must not depend on either delay.
static int delayed_callbacks(unsigned fade,bool ready_early)
{
    WdDeck d;
    WdTransition t={};
    wd_deck_reset(&d);
    CHECK(wd_deck_add(&d,10,0,WD_COVER) && wd_deck_add(&d,10,1,WD_COVER));
    CHECK(wd_deck_start(&d,WD_LOOP,1,0,0)==0);
    wd_deck_ready(&d,true,10000,0,0);
    uint64_t deadline=10000;
    for (unsigned i=0;i<10000;i++) {
        uint64_t start=deadline-fade;
        unsigned delay=1+i%67,overrun=(i*19)%31;
        bool photo=(i&1)!=0;
        uint64_t now=start+delay;
        CHECK(wd_transition_tick(&t,&d,start-500,0,true,fade)==(int)(!photo));
        wd_transition_ready(&t,&d,ready_early ? start-150 : now,photo,photo ? 10000 : 0,photo);
        CHECK(wd_transition_weight(&t,now)==(int)wd_weight(delay,fade));
        CHECK(t.blend.span==fade && t.blend.end.deadline==deadline);
        now=deadline+overrun;
        CHECK(wd_transition_weight(&t,now)==WD_UNITY);
        wd_transition_commit(&t,&d,now,0);
        deadline+=10000-fade;
        CHECK(d.timer.running && d.timer.deadline==deadline);
        CHECK(wd_deck_position(&d,now)==fade+overrun);
    }
    return 0;
}

static int short_loop(void)
{
    WdDeck d;
    WdTransition t={};
    WdResume r={};
    WdMoment m;
    uint64_t media[]={10000,1000};
    wd_deck_reset(&d);
    CHECK(wd_deck_add(&d,0,0,WD_COVER) && wd_deck_add(&d,10,1,WD_COVER));
    CHECK(wd_deck_start(&d,WD_LOOP,1,0,0)==0);
    wd_deck_ready(&d,true,10000,0,0);
    wd_transition_tick(&t,&d,700,700,false,4000);
    wd_resume_hold(&r,700,true);
    CHECK(wd_resume_step(&r,&t,&d,media,8350,4000,8350,&m));
    CHECK(m.position_ms==8350 && m.intro_ms==2350 && m.incoming==1);
    CHECK(wd_incoming_position(&m,media)==350);
    media[1]=0;
    CHECK(wd_incoming_position(&m,media)==2350);
    media[1]=1000;
    wd_transition_ready(&t,&d,8350,true,1000,false);
    CHECK(wd_transition_weight(&t,8350)==(int)wd_weight(2350,4000));
    CHECK(wd_resume_step(&r,&t,&d,media,9000,4000,9000,&m));
    CHECK(m.position_ms==9000 && m.intro_ms==3000 && wd_incoming_position(&m,media)==0);
    CHECK(t.primed && wd_transition_weight(&t,9000)==(int)wd_weight(3000,4000));
    CHECK(wd_resume_step(&r,&t,&d,media,10020,4000,10020,&m));
    CHECK(wd_current(&m.at)==1 && m.position_ms==20 && m.left==5980);
    CHECK(m.incoming==WD_STAY && wd_incoming_position(&m,media)==0);
    return 0;
}

// A pair of six-second steps with a two-second overlap repeats every
// eight seconds. Media times must be relative to the correct occurrence
// when one or both decoders are still preparing through a complete cycle.
static int repeat_visit(void)
{
    for (unsigned cycles=1;cycles<=2;cycles++) for (int short_b=0;short_b<2;short_b++) {
        WdDeck d;
        WdTransition t={};
        WdResume r={};
        WdMoment m;
        uint64_t media[]={10000,short_b ? 1000 : 10000};
        wd_deck_reset(&d);
        CHECK(wd_deck_add(&d,6,0,WD_COVER) && wd_deck_add(&d,6,1,WD_COVER));
        CHECK(wd_deck_start(&d,WD_LOOP,1,0,0)==0);
        wd_deck_ready(&d,true,media[0],0,0);
        wd_transition_tick(&t,&d,810,810,false,2000);
        wd_resume_hold(&r,810,true);
        CHECK(wd_resume_step(&r,&t,&d,media,4630,2000,4630,&m));
        CHECK(wd_current(&m.at)==0 && m.position_ms==4630 && m.left==1370);
        CHECK(m.incoming==1 && wd_incoming_position(&m,media)==630);
        wd_transition_ready(&t,&d,4630,true,media[1],false);

        unsigned now=4000+8000*cycles+1320;
        CHECK(wd_resume_step(&r,&t,&d,media,now,2000,now,&m));
        CHECK(wd_current(&m.at)==0 && m.position_ms==5320 && m.left==680);
        CHECK(t.primed && m.incoming==1 && m.intro_ms==1320);
        CHECK(wd_incoming_position(&m,media)==1320%media[1]);
        now+=1090;
        CHECK(wd_resume_step(&r,&t,&d,media,now,2000,now,&m));
        CHECK(wd_current(&m.at)==1 && m.position_ms==2410%media[1] && m.left==3590);
        CHECK(!t.active && m.incoming==WD_STAY);
    }
    return 0;
}

static int restore(void)
{
    WdDeck d;
    WdTransition t={};
    WdResume r={};
    WdMoment m;
    uint64_t media[]={10000,10000};
    wd_deck_reset(&d);
    CHECK(wd_deck_add(&d,0,0,WD_COVER) && wd_deck_add(&d,0,1,WD_COVER));
    CHECK(wd_deck_start(&d,WD_LOOP,1,0,0)==0);
    wd_deck_ready(&d,true,10000,0,0);
    wd_transition_tick(&t,&d,700,700,false,2000);
    wd_resume_hold(&r,700,true);
    CHECK(wd_resume_step(&r,&t,&d,media,9000,2000,9000,&m));
    CHECK(m.position_ms==9000 && m.intro_ms==1000 && m.incoming==1);
    wd_transition_ready(&t,&d,9600,true,10000,false);
    CHECK(wd_resume_step(&r,&t,&d,media,9835,2000,9835,&m));
    CHECK(m.position_ms==9835 && m.intro_ms==1835 && m.left==165 && r.pass==2);
    CHECK(t.primed && t.video && t.media_ms==10000 && wd_transition_weight(&t,9835)==(int)wd_weight(1835,2000));
    // The correction seek completed on the other side of the boundary.
    CHECK(wd_resume_step(&r,&t,&d,media,10054,2000,10054,&m));
    CHECK(wd_current(&m.at)==1 && m.position_ms==2054 && m.incoming==WD_STAY && !t.active);
    CHECK(wd_resume_step(&r,&t,&d,media,10070,2000,10070,&m));
    CHECK(!r.pass && !r.clock.running && m.position_ms==2070);
    CHECK(!wd_resume_step(&r,&t,&d,media,10075,2000,10075,&m));
    wd_transition_tick(&t,&d,10070,10070,true,2000);
    CHECK(d.timer.deadline==18000);
    // One more hide interrupts preparation. Manual pause counts neither
    // toward the hidden interval nor the part that was already visible.
    wd_transition_tick(&t,&d,10300,10300,false,2000);
    wd_resume_hold(&r,10300,true);
    CHECK(wd_resume_step(&r,&t,&d,media,12000,2000,12000,&m) && m.position_ms==4000);
    wd_resume_hold(&r,12300,true);
    wd_resume_hold(&r,12600,false);
    CHECK(wd_resume_step(&r,&t,&d,media,15600,2000,15600,&m) && m.position_ms==4600);
    r=(WdResume){};
    wd_transition_tick(&t,&d,15600,15600,true,2000);
    CHECK(d.timer.deadline==21000);
    CHECK(wd_transition_tick(&t,&d,18400,18400,true,2000)==0);
    wd_transition_ready(&t,&d,18700,true,10000,false);
    CHECK(wd_transition_weight(&t,19000)==0);
    CHECK(wd_transition_weight(&t,21052)==WD_UNITY);
    wd_transition_commit(&t,&d,21052,21052);
    CHECK(d.timer.deadline==29000 && wd_deck_position(&d,21052)==2052);

    // Cover arrives before the delayed transition callback. Both after a
    // prepared dissolve and with no cue at all, keep the 603 ms overrun.
    for (int cue=0;cue<2;cue++) {
        CHECK(wd_deck_start(&d,WD_LOOP,1,0,0)==0);
        wd_deck_ready(&d,true,10000,0,0);
        if (cue) {
            CHECK(wd_transition_tick(&t,&d,7800,0,true,2000)==1);
            wd_transition_ready(&t,&d,7990,true,10000,false);
            CHECK(wd_transition_weight(&t,8000)==0);
        }
        wd_transition_tick(&t,&d,10603,0,false,2000);
        wd_resume_hold(&r,10603,true);
        wd_transition_tick(&t,&d,11500,0,false,2000);
        CHECK(wd_resume_step(&r,&t,&d,media,13401,2000,0,&m));
        CHECK(wd_current(&m.at)==1 && m.position_ms==5401 && m.left==4599);
        CHECK(wd_resume_step(&r,&t,&d,media,13900,2000,0,&m));
        CHECK(m.position_ms==5900 && m.left==4100 && !t.active);
        r=(WdResume){};
    }
    // The last item of Once is held. Its own playhead includes that time.
    CHECK(wd_deck_start(&d,WD_ONCE,1,1,0)==1);
    wd_deck_ready(&d,true,10000,0,0);
    wd_transition_tick(&t,&d,10603,0,false,2000);
    wd_resume_hold(&r,10603,true);
    CHECK(wd_resume_step(&r,&t,&d,media,13401,2000,0,&m));
    CHECK(wd_current(&m.at)==1 && m.ended && m.position_ms==3401);
    r=(WdResume){};

    // A one-item deck has no step timer. Thousands of sub-frame pauses
    // must not accumulate the decoder's frame rounding errors.
    wd_deck_reset(&d);
    CHECK(wd_deck_add(&d,0,0,WD_COVER) && wd_deck_start(&d,WD_LOOP,1,0,0)==0);
    wd_deck_ready(&d,true,10000,100,100);
    for (uint64_t i=0;i<10000;i++) {
        uint64_t start=100+i*91;
        wd_transition_tick(&t,&d,start+17,0,false,2000);
        wd_resume_hold(&r,start+17,true);
        CHECK(wd_resume_step(&r,&t,&d,media,start+65,2000,0,&m));
        CHECK(wd_resume_step(&r,&t,&d,media,start+91,2000,0,&m));
        CHECK(m.position_ms==((i+1)*91)%10000 && m.ended && m.incoming==WD_STAY);
        r=(WdResume){};
        wd_transition_tick(&t,&d,start+91,0,true,2000);
    }

    // A civil-time boundary and midnight can occur during decoder setup.
    wd_deck_reset(&d);
    CHECK(wd_deck_add(&d,0,0,WD_COVER) && wd_deck_add(&d,0,1439,WD_COVER));
    CHECK(wd_deck_start(&d,WD_DAILY,0,-1,WD_DAY-6100)==1);
    wd_deck_ready(&d,true,10000,0,WD_DAY-6100);
    wd_transition_tick(&t,&d,400,WD_DAY-5700,false,2000);
    wd_resume_hold(&r,400,true);
    CHECK(wd_resume_step(&r,&t,&d,media,6000,2000,WD_DAY-100,&m));
    CHECK(m.incoming==0 && m.intro_ms==1900);
    CHECK(wd_resume_step(&r,&t,&d,media,6450,2000,350,&m));
    CHECK(wd_current(&m.at)==0 && m.incoming==WD_STAY && m.position_ms==2350);
    return 0;
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    WdDeck d;
    wd_deck_reset(&d);
    CHECK(wd_deck_start(&d,WD_LOOP,1,-1,0)==WD_NO_MEDIA);
    CHECK(!wd_deck_add(&d,86401,0,WD_COVER));
    CHECK(wd_deck_add(&d,3,420,WD_COVER));
    CHECK(wd_deck_add(&d,0,900,WD_CONTAIN));
    CHECK(wd_deck_add(&d,2,1140,WD_CENTER));
    CHECK(wd_deck_start(&d,WD_ONCE,1,-1,0)==0);
    CHECK(!wd_deck_add(&d,1,1,WD_COVER));
    CHECK(wd_deck_wait(&d,100)==WD_STAY);
    wd_deck_ready(&d,false,0,200,0);
    CHECK(wd_deck_tick(&d,1700,0,false)==WD_STAY && wd_deck_wait(&d,2000)==WD_STAY);
    CHECK(wd_deck_tick(&d,4600,0,true)==WD_STAY && wd_deck_wait(&d,4600)==1500);
    CHECK(wd_deck_tick(&d,6100,0,true)==1 && wd_deck_wait(&d,6200)==WD_STAY);
    wd_deck_ready(&d,true,2345,6700,0);
    CHECK(wd_deck_wait(&d,6700)==2345 && wd_deck_tick(&d,9044,0,true)==WD_STAY);
    CHECK(wd_deck_tick(&d,9045,0,true)==2);
    wd_deck_ready(&d,false,0,9600,0);
    CHECK(wd_deck_tick(&d,11600,0,true)==WD_STAY && wd_deck_wait(&d,11600)==WD_STAY);
    CHECK(wd_deck_move(&d,-1)==1 && wd_deck_skip(&d)==0 && wd_deck_skip(&d)==WD_NO_MEDIA);
    CHECK(wd_deck_start(&d,WD_DAILY,0,-1,0)==2);
    wd_deck_ready(&d,false,0,0,0);
    CHECK(wd_deck_wait(&d,0)==420*60000);
    CHECK(wd_deck_tick(&d,1000,1000,false)==WD_STAY);
    CHECK(wd_deck_tick(&d,2000,940*60000,true)==1);
    wd_deck_ready(&d,true,1000,2001,940*60000);
    CHECK(wd_deck_wait(&d,2001)==200*60000);
    CHECK(wd_deck_move(&d,1)==2);
    wd_deck_ready(&d,false,0,2020,940*60000);
    CHECK(wd_deck_tick(&d,2021,941*60000,true)==WD_STAY);
    d.dark=true;
    CHECK(wd_deck_start(&d,WD_PRESET_COUNT,0,-1,0)==WD_NO_MEDIA);
    CHECK(wd_deck_start(&d,WD_PRESET_THEME,0,-1,0)==1);
    wd_deck_ready(&d,true,200,0,0);
    CHECK(wd_deck_wait(&d,0)==WD_STAY && wd_deck_tick(&d,999999,0,true)==WD_STAY);
    d.dark=false;
    CHECK(wd_deck_tick(&d,1,0,false)==WD_STAY && wd_deck_tick(&d,2,0,true)==0);
    wd_deck_ready(&d,false,0,3,0);
    CHECK(wd_deck_move(&d,-1)==2);
    wd_deck_ready(&d,false,0,4,0);
    CHECK(wd_deck_tick(&d,5000,0,true)==WD_STAY);
    d.dark=true;
    CHECK(wd_deck_tick(&d,5001,0,true)==1);
    CHECK(wd_deck_skip(&d)==2);
    wd_deck_ready(&d,false,0,5002,0);
    CHECK(wd_deck_tick(&d,5003,0,true)==WD_STAY && wd_deck_wait(&d,5003)==WD_STAY);
    d.dark=false;
    CHECK(wd_deck_tick(&d,5004,0,true)==0);
    d.dark=true; // Appearance changed while loading the light item.
    wd_deck_ready(&d,false,0,5005,0);
    CHECK(wd_deck_wait(&d,5006)==0 && wd_deck_tick(&d,5006,0,true)==1);
    CHECK(wd_deck_start(&d,WD_PRESET_SIGNIN,0,-1,0)==0);
    wd_deck_ready(&d,false,0,0,0);
    CHECK(wd_deck_wait(&d,0)==3000);
    CHECK(wd_deck_start(&d,WD_SHUFFLE,400,-1,0)>=0);
    CHECK(wd_deck_skip(&d)>=0 && wd_deck_skip(&d)>=0 && wd_deck_skip(&d)==WD_NO_MEDIA);
    CHECK(wd_deck_wait(&d,3333)==WD_STAY);
    wd_deck_reset(&d);
    CHECK(wd_deck_add(&d,0,0,WD_STRETCH) && wd_deck_start(&d,WD_LOOP,0,-1,0)==0);
    wd_deck_ready(&d,false,0,0,0);
    CHECK(wd_deck_wait(&d,0)==WD_STAY);
    d.dark=true;
    CHECK(wd_deck_start(&d,WD_PRESET_THEME,0,-1,0)==0);
    wd_deck_ready(&d,false,0,0,0);
    d.dark=false;
    CHECK(wd_deck_tick(&d,3,0,true)==WD_STAY);
    wd_deck_reset(&d);
    CHECK(wd_deck_add(&d,10,10,WD_COVER));
    CHECK(wd_deck_add(&d,0,1438,WD_COVER));
    CHECK(wd_deck_add(&d,10,0,WD_COVER));
    CHECK(wd_deck_start(&d,WD_ONCE,1,-1,0)==0);
    wd_deck_ready(&d,false,0,0,0);
    WdBlend mix={};
    CHECK(wd_deck_delay(&d,0,0)==10000 && wd_deck_delay(&d,0,5000)==4250);
    CHECK(wd_deck_cue(&d,&mix,4000,4000,5000)==WD_STAY);
    CHECK(wd_deck_cue(&d,&mix,4250,4250,5000)==1 && mix.end.deadline==10000);
    CHECK(wd_deck_cue(&d,&mix,4251,4251,5000)==WD_STAY);
    wd_blend_limit(&mix,wd_deck_duration(&d,true,10000));
    CHECK(wd_blend_start(&mix,5000) && mix.span==5000);
    wd_deck_accept(&d,true,10000,10000,10000,mix.span);
    CHECK(wd_deck_wait(&d,10000)==5000 && wd_deck_delay(&d,10000,5000)==0);
    CHECK(wd_deck_cue(&d,&mix,10000,10000,5000)==2 && mix.end.deadline==15000);
    CHECK(wd_blend_start(&mix,10200) && mix.span==4800);
    wd_deck_accept(&d,false,0,15000,15000,mix.span);
    CHECK(wd_deck_delay(&d,15000,5000)==5200 && wd_deck_cue(&d,&mix,18000,18000,5000)==WD_STAY);
    CHECK(wd_deck_tick(&d,20200,20200,true)==WD_STAY && d.finished);
    CHECK(wd_deck_start(&d,WD_DAILY,0,-1,WD_DAY-5400)==1);
    wd_deck_ready(&d,true,4000,1000,WD_DAY-5400);
    CHECK(wd_deck_cue(&d,&mix,1000,WD_DAY-5400,5000)==2 && mix.end.deadline==6400);
    CHECK(wd_blend_start(&mix,1400));
    wd_deck_accept(&d,false,0,6400,0,mix.span);
    CHECK(wd_deck_wait(&d,6400)==600000);
    CHECK(wd_deck_start(&d,WD_PRESET_THEME,1,-1,0)==0);
    wd_deck_ready(&d,false,0,0,0);
    CHECK(wd_deck_cue(&d,&mix,5000,0,5000)==WD_STAY);
    WdTransition t={};
    CHECK(wd_deck_start(&d,WD_LOOP,1,0,0)==0);
    wd_deck_ready(&d,false,0,0,0);
    CHECK(wd_transition_delay(&t,&d,0,5000)==4250);
    CHECK(wd_transition_tick(&t,&d,4250,4250,true,5000)==1 && t.active && t.early);
    CHECK(wd_transition_delay(&t,&d,4250,5000)==WD_STAY);
    wd_transition_ready(&t,&d,4500,true,4000,true);
    CHECK(t.blend.span==2000 && wd_transition_delay(&t,&d,4500,5000)==3500);
    CHECK(wd_transition_weight(&t,7999)==WD_STAY && wd_transition_weight(&t,8000)==0);
    CHECK(wd_transition_weight(&t,9000)==WD_UNITY/2);
    CHECK(wd_transition_tick(&t,&d,9000,9000,false,5000)==WD_STAY);
    CHECK(wd_transition_delay(&t,&d,18000,5000)==WD_STAY);
    CHECK(wd_transition_weight(&t,18000)==WD_UNITY/2);
    CHECK(wd_transition_tick(&t,&d,18000,18000,true,5000)==WD_STAY);
    CHECK(wd_transition_weight(&t,19000)==WD_UNITY);
    wd_transition_commit(&t,&d,19000,19000);
    CHECK(!t.active && wd_deck_wait(&d,19000)==2000 && wd_current(&d.sequence)==1);
    CHECK(wd_transition_move(&t,&d,19001,1,5000)==2 && t.blend.span==300);
    wd_transition_ready(&t,&d,19001,false,0,false);
    CHECK(wd_transition_weight(&t,19001)==0 && wd_transition_weight(&t,19151)==WD_UNITY/2);
    wd_transition_commit(&t,&d,19151,0);
    CHECK(wd_deck_wait(&d,19151)==9850);
    CHECK(wd_transition_move(&t,&d,19200,-1,0)==1);
    wd_transition_ready(&t,&d,19300,true,3000,true);
    CHECK(wd_transition_weight(&t,19300)==WD_UNITY);
    wd_transition_cancel(&t,&d);
    CHECK(wd_current(&d.sequence)==2 && wd_deck_wait(&d,19300)==9701);
    CHECK(wd_transition_move(&t,&d,20000,1,5000)==0);
    CHECK(wd_transition_skip(&t,&d,20100)==1 && wd_transition_skip(&t,&d,20200)==WD_STAY);
    CHECK(wd_current(&d.sequence)==2 && d.finished && !t.active);
    CHECK(wd_transition_move(&t,&d,20300,1,5000)==0);
    wd_transition_cancel(&t,&d);
    CHECK(wd_deck_start(&d,WD_SHUFFLE,400,-1,0)>=0);
    d.sequence.cursor=2;
    WdSequence prior=d.sequence;
    wd_deck_ready(&d,false,0,0,0);
    CHECK(wd_transition_move(&t,&d,1200,1,5000)>=0);
    wd_transition_cancel(&t,&d);
    CHECK(d.sequence.cursor==prior.cursor && d.sequence.seed==prior.seed &&
          wd_current(&d.sequence)==wd_current(&prior));
    CHECK(wd_deck_start(&d,WD_PRESET_THEME,1,-1,0)==0);
    wd_deck_ready(&d,false,0,0,0);
    d.dark=true;
    CHECK(wd_transition_tick(&t,&d,1,0,true,5000)==1 && !t.early);
    wd_transition_ready(&t,&d,2,false,0,true);
    CHECK(wd_transition_weight(&t,2)==0 && wd_transition_weight(&t,302)==WD_UNITY);
    wd_transition_commit(&t,&d,302,0);
    CHECK(wd_current(&d.sequence)==1 && wd_transition_delay(&t,&d,302,5000)==WD_STAY);
    // Both decoders may have been discarded. Restore the exact timeline,
    // keeping the overlap frozen until the replacement frames arrive.
    uint64_t media[3]={10000,12000,4000};
    WdMoment m;
    CHECK(wd_deck_start(&d,WD_LOOP,1,0,0)==0);
    wd_deck_ready(&d,true,10000,0,0);
    CHECK(!wd_transition_follow(&t,&d,media,2000,5300,5000,0,&m));
    CHECK(wd_transition_tick(&t,&d,2000,2000,false,5000)==WD_STAY);
    CHECK(wd_transition_follow(&t,&d,media,2000,5500,5000,7500,&m));
    CHECK(wd_current(&m.at)==0 && m.position_ms==7500 && m.incoming==1 && m.intro_ms==2500);
    CHECK(t.active && !t.primed && !d.prepared && wd_current(&d.sequence)==1);
    CHECK(wd_transition_delay(&t,&d,9000,5000)==WD_STAY);
    wd_transition_ready(&t,&d,9300,true,12000,true);
    CHECK(wd_transition_weight(&t,9600)==WD_UNITY/2);
    CHECK(wd_transition_tick(&t,&d,9600,9600,true,5000)==WD_STAY);
    CHECK(wd_transition_delay(&t,&d,9600,5000)==2500);
    CHECK(wd_transition_tick(&t,&d,9700,9700,false,5000)==WD_STAY);
    CHECK(wd_transition_follow(&t,&d,media,7600,3400,5000,13100,&m));
    CHECK(!t.active && d.prepared && wd_current(&d.sequence)==1);
    CHECK(m.position_ms==6000 && m.incoming==WD_STAY && m.left==6000);
    CHECK(wd_transition_tick(&t,&d,14000,14000,true,5000)==WD_STAY);
    CHECK(wd_transition_delay(&t,&d,14000,5000)==250);
    CHECK(wd_transition_tick(&t,&d,14250,14250,true,5000)==2);
    CHECK(wd_transition_tick(&t,&d,14250,14250,false,5000)==WD_STAY);
    CHECK(wd_transition_follow(&t,&d,media,6250,7250,5000,21500,&m));
    CHECK(wd_current(&m.at)==2 && m.position_ms==2500 && m.left==3500 && m.incoming==0);
    wd_transition_cancel(&t,&d);
    CHECK(d.timer.left==3500 && !d.timer.running);
    CHECK(wd_deck_start(&d,WD_DAILY,0,-1,WD_DAY-7200)==1);
    wd_deck_ready(&d,true,12000,0,WD_DAY-7200);
    wd_transition_tick(&t,&d,0,WD_DAY-7200,false,5000);
    CHECK(wd_transition_follow(&t,&d,media,6000,4700,5000,WD_DAY-2500,&m));
    CHECK(m.incoming==2 && wd_current(&m.at)==1 && m.intro_ms==2500 && m.position_ms==10700);
    CHECK(d.scheduled==2 && t.scheduled==1);
    wd_transition_ready(&t,&d,0,true,4000,false);
    wd_transition_tick(&t,&d,0,WD_DAY-2500,true,5000);
    wd_transition_commit(&t,&d,2500,0);
    CHECK(wd_current(&d.sequence)==2 && wd_deck_wait(&d,2500)==600000);
    CHECK(wd_deck_start(&d,WD_ONCE,0,-1,0)==0);
    wd_deck_ready(&d,true,10000,0,0);
    wd_transition_tick(&t,&d,0,0,false,0);
    CHECK(wd_transition_follow(&t,&d,media,0,37250,0,37250,&m));
    CHECK(m.ended && wd_current(&m.at)==2 && m.position_ms==3250 && m.incoming==WD_STAY);
    CHECK(wd_transition_follow(&t,&d,media,3250,1200,0,38450,&m) && m.position_ms==450);
    CHECK(wd_deck_start(&d,WD_PRESET_THEME,0,-1,0)==1);
    wd_deck_ready(&d,true,12000,0,0);
    d.dark=false;
    CHECK(wd_transition_follow(&t,&d,media,510,2000,5000,2000,&m));
    CHECK(wd_current(&m.at)==0 && !m.position_ms && d.scheduled==0);
    CHECK(wd_transition_follow(&t,&d,media,0,3210,5000,5210,&m));
    CHECK(m.position_ms==3210 && m.incoming==WD_STAY && !m.ended);
    CHECK(short_loop()==0);
    CHECK(repeat_visit()==0);
    CHECK(delayed_callbacks(4000,true)==0 && delayed_callbacks(4000,false)==0);
    CHECK(delayed_callbacks(500,true)==0 && delayed_callbacks(500,false)==0);
    CHECK(restore()==0);
    puts("deck OK");
    return 0;
}
