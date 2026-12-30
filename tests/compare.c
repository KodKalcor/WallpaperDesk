#include "compare.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"compare:%d %s\n",__LINE__,#test); return 1; } } while (0)
static WdComparison result;

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    uint8_t input[]={0,255,1,1,0,255},uv[]={128,128};
    uint8_t output[24];
    memset(output,128,sizeof(output));
    WdPixels f[]={{input,uv,4,2,2},{output,output+16,4,4,4}};
    CHECK(wd_compare_nv12(f,WD_BT709,true,&result));
    CHECK(result.width==4 && result.height==4);
    uint32_t gradient[]={0xff000000,0xff404040,0xffbfbfbf,0xffffffff};
    for (int i=0;i<4;i++) {
        CHECK(!memcmp(&result.pixels[0][i*4],gradient,sizeof(gradient)));
        for (int x=0;x<4;x++) CHECK(result.pixels[1][i*4+x]==0xff808080);
    }
    memset(input,81,sizeof(input));
    uv[0]=90;
    uv[1]=240;
    CHECK(wd_compare_nv12(f,WD_BT601,false,&result));
    CHECK(result.pixels[0][15]==0xffff0000);
    CHECK(wd_compare_nv12(f,WD_BT709,false,&result));
    CHECK(result.pixels[0][0]==0xffff1800);
    CHECK(wd_compare_nv12(f,WD_BT2020,false,&result));
    CHECK(result.pixels[0][0]==0xffff0a00);
    CHECK(!wd_compare_nv12(f,(WdMatrix)-1,false,&result));
    f[0].stride=SIZE_MAX;
    CHECK(!wd_compare_nv12(f,WD_BT709,false,&result));
    f[0].stride=1;
    CHECK(!wd_compare_nv12(f,WD_BT709,false,&result));
    f[0].stride=4;
    f[1].height=3;
    CHECK(!wd_compare_nv12(f,WD_BT709,false,&result));
    f[1].height=4;
    f[1].uv=nullptr;
    CHECK(!wd_compare_nv12(f,WD_BT709,false,&result));

    // Exactly the same pixel centers on both sides, even when either
    // crop origin lands on the second pixel in a 4:2:0 sample pair.
    int w=WD_PATCH_WIDTH+106,h=WD_PATCH_HEIGHT+390;
    uint8_t *large=malloc((size_t)w*h*3/2);
    CHECK(large);
    for (int y=0;y<h;y++) for (int x=0;x<w;x++) large[y*w+x]=(uint8_t)(y*13+x);
    memset(large+w*h,128,(size_t)w*h/2);
    f[0]=f[1]=(WdPixels){large,large+w*h,(size_t)w,w,h};
    CHECK(wd_compare_nv12(f,WD_BT601,true,&result));
    CHECK(result.width==WD_PATCH_WIDTH && result.height==WD_PATCH_HEIGHT);
    CHECK(!memcmp(result.pixels[0],result.pixels[1],sizeof(result.pixels[0])));
    for (int y=0;y<result.height;y++) for (int x=0;x<result.width;x++) {
        uint32_t level=large[(y+195)*w+x+53];
        CHECK(result.pixels[1][y*result.width+x]==(0xff000000u|level*0x010101u));
    }
    free(large);
    puts("Preview: bilinear reference, aligned crop, SDR color and stride checks OK");
    return 0;
}
