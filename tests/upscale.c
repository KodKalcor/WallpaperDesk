#include "upscale.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"upscale:%d %s\n",__LINE__,#test); return 1; } } while (0)

// Repeating phases on both sides of the short-row boundary, padded inputs,
// both chroma channels and all sharpening settings. Fingerprint the entire
// result so a vectorized path cannot change rounding or read stale edges.
static int phases(void)
{
    uint64_t check=0;
    uint32_t random=0x5b4aa9d1;
    uint8_t input[144*36*3/2],output[384*72*3/2];
    for (int ratio=0;ratio<3;ratio++) for (int w=2;w<=128;w+=2) {
        if (ratio==2 && (w%4)) continue;
        int target=ratio==0 ? 2*w : ratio==1 ? 3*w : 3*w/2;
        int h=2+2*(w%18),stride=w+11;
        size_t length=(size_t)target*(2*h)*3/2;
        for (int mode=0;mode<WD_DETAIL_COUNT;mode++) {
            WdUpscale *p=wd_upscale_new(w,h,target,2*h,(WdDetail)mode);
            CHECK(p);
            for (int turn=0;turn<2;turn++) {
                for (int i=0;i<stride*h*3/2;i++) {
                    random=random*1664525u+1013904223u;
                    input[i]=(uint8_t)(random>>24);
                }
                CHECK(wd_upscale_nv12(p,input,input+stride*h,stride,output,length));
                for (size_t i=0;i<length;i++) check=check*257+output[i];
            }
            wd_upscale_free(p);
        }
    }
    CHECK(check==UINT64_C(0xdaa9ee3a4ae9b36a));
    return 0;
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    int w,h;
    CHECK(!phases());
    CHECK(wd_scale_dimensions(640,360,WD_SCALE_FHD,&w,&h) && w==1920 && h==1080);
    CHECK(wd_scale_dimensions(480,640,WD_SCALE_QHD,&w,&h) && w==1440 && h==1920);
    CHECK(wd_scale_dimensions(360,640,WD_SCALE_UHD,&w,&h) && w==2160 && h==3840);
    CHECK(wd_scale_dimensions(320,180,WD_SCALE_DOUBLE,&w,&h) && w==640 && h==360);
    CHECK(!wd_scale_dimensions(1920,1080,WD_SCALE_HD,&w,&h));
    CHECK(!wd_scale_dimensions(2560,1440,WD_SCALE_DOUBLE,&w,&h));
    CHECK(!wd_scale_dimensions(100,101,WD_SCALE_HD,&w,&h));
    CHECK(!wd_scale_dimensions(INT32_MAX,INT32_MAX,WD_SCALE_DOUBLE,&w,&h));
    CHECK(!wd_upscale_new(0,0,640,480,WD_DETAIL_BALANCED));
    CHECK(!wd_upscale_new(640,480,640,480,WD_DETAIL_BALANCED));
    CHECK(!wd_upscale_new(320,180,640,360,WD_DETAIL_COUNT));
    CHECK(!wd_upscale_uses_avx2(nullptr));
    WdUpscale *probe=wd_upscale_new(16,16,32,32,WD_DETAIL_BALANCED);
    CHECK(probe);
#if defined(WD_BASELINE_SCALE) || (!defined(__i386__) && !defined(__x86_64__))
    CHECK(!wd_upscale_uses_avx2(probe));
#endif
    puts(wd_upscale_uses_avx2(probe) ? "Scaler kernel: AVX2" : "Scaler kernel: baseline");
    wd_upscale_free(probe);
    uint8_t src[]={0,1,2,3,4,5,6,7,10,11,12,13};
    uint8_t rotated[sizeof(src)],again[sizeof(src)];
    CHECK(wd_rotate_nv12(src,src+8,4,4,2,90,rotated,sizeof(rotated)));
    CHECK(!memcmp(rotated,(uint8_t[]){4,0,5,1,6,2,7,3,10,11,12,13},sizeof(src)));
    CHECK(wd_rotate_nv12(rotated,rotated+8,2,2,4,270,again,sizeof(again)));
    CHECK(!memcmp(again,src,sizeof(src)));
    CHECK(wd_rotate_nv12(src,src+8,4,4,2,180,rotated,sizeof(rotated)));
    CHECK(!memcmp(rotated,(uint8_t[]){7,6,5,4,3,2,1,0,12,13,10,11},sizeof(src)));
    CHECK(!wd_rotate_nv12(src,src+8,4,4,2,42,rotated,sizeof(rotated)));
    uint8_t y[15]={},u[4]={},v[4]={},vu[6]={};
    WdPlane split[]={{y,11,7,1},{u,2,4,1},{v,2,4,1}};
    CHECK(wd_nv12_planes(split,4,2,src,sizeof(src),false));
    CHECK(!memcmp(y,(uint8_t[]){0,1,2,3,0,0,0,4,5,6,7},11));
    CHECK(u[0]==10 && u[1]==12 && v[0]==11 && v[1]==13);
    CHECK(wd_nv12_planes(split,4,2,again,sizeof(again),true));
    CHECK(!memcmp(again,src,sizeof(src)));
    WdPlane swapped[]={{y,11,7,1},{vu+1,3,4,2},{vu,4,4,2}};
    CHECK(wd_nv12_planes(swapped,4,2,src,sizeof(src),false));
    CHECK(!memcmp(vu,(uint8_t[]){11,10,13,12,0,0},sizeof(vu)));
    CHECK(wd_nv12_planes(swapped,4,2,again,sizeof(again),true));
    CHECK(!memcmp(again,src,sizeof(src)));
    y[0]=91;
    swapped[2].bytes=2;
    CHECK(!wd_nv12_planes(swapped,4,2,src,sizeof(src),false) && y[0]==91);
    split[0].row=SIZE_MAX;
    CHECK(!wd_nv12_planes(split,4,2,again,sizeof(again),true));
    split[0].row=0;
    CHECK(!wd_nv12_planes(split,4,2,again,sizeof(again),true));
    for (int height=2;height<=38;height+=2) for (int width=2;width<=42;width+=2) {
        size_t pitch=width+11,raw=pitch*height*3/2;
        int target=width*2+10,lines=height*2+6;
        size_t luma=target*lines,n=luma*3/2;
        uint8_t *input=malloc(raw),*out=malloc(n+2);
        CHECK(input && out);
        memset(input,0xfe,raw);
        memset(out,0x55,n+2);
        for (int j=0;j<height;j++) memset(input+j*pitch,81,width);
        for (int j=0;j<height/2;j++) for (int i=0;i<width;i+=2) {
            input[(height+j)*pitch+i]=90;
            input[(height+j)*pitch+i+1]=240;
        }
        WdUpscale *p=wd_upscale_new(width,height,target,lines,(WdDetail)(width%3));
        CHECK(p && !wd_upscale_nv12(p,input,input+pitch*height,pitch,out+1,n-1));
        CHECK(wd_upscale_nv12(p,input,input+pitch*height,pitch,out+1,n));
        for (size_t i=0;i<luma;i++) CHECK(out[i+1]==81);
        for (size_t i=luma;i<n;i+=2) CHECK(out[i+1]==90 && out[i+2]==240);
        CHECK(out[0]==0x55 && out[n+1]==0x55);
        for (int j=0;j<height;j++) {
            memset(input+j*pitch,16,width/2);
            memset(input+j*pitch+width/2,235,width/2);
        }
        CHECK(wd_upscale_nv12(p,input,input+pitch*height,pitch,out+1,n));
        for (int j=0;j<lines;j++) {
            CHECK(out[1+j*target]<=17 && out[(j+1)*target]>=234);
            CHECK(!memcmp(out+1,out+1+j*target,target));
        }
        wd_upscale_free(p);
        free(input);
        free(out);
    }
    puts("NV12 dimensions, planar and interleaved YUV, rotation, 960 phase checks, 399 padded frames and edges OK");
    return 0;
}
