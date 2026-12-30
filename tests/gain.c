#include "render.h"
#include <stdio.h>

static double amplitude(unsigned volume,unsigned weight)
{
    double ratio=wd_mpv_level(volume,wd_pack_weight(weight))/(volume*1000.);
    return ratio*ratio*ratio;
}

int main(void)
{
    if (wd_mpv_level(0,UINT16_MAX) || wd_pack_weight(0) ||
        wd_pack_weight(65536)!=UINT16_MAX) return 1;
    double worst=0;
    for (unsigned volume=1;volume<=100;volume++) {
        if (wd_mpv_level(volume,UINT16_MAX)!=1000*volume) return 1;
        double previous=-1;
        for (unsigned i=0;i<=65536;i+=8) {
            double a=amplitude(volume,i),b=amplitude(volume,65536-i);
            if (a<previous || a>1 || fabs(a-i/65536.)>.0016) return 1;
            double error=fabs(a+b-1);
            if (error>.002) return 1;
            if (error>worst) worst=error;
            previous=a;
        }
    }
    printf("Complementary linear gain at 100 volume levels, max error %.6f\n",worst);
    return 0;
}
