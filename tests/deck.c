#include "deck.h"
#include <stdio.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d %s\n",__FILE__,__LINE__,#test); return 1; } } while (0)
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
    puts("deck OK");
    return 0;
}
