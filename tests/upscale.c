#include "upscale.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"upscale:%d %s\n",__LINE__,#test); return 1; } } while (0)

static int choices(void)
{
    WdRect full={0,0,1920,1080},wide={-1920,0,3840,1080},vertical={0,-1920,1080,1920};
    WdRect pair[]={{-1920,0,1920,1080},{0,0,2560,1440}};
    unsigned all=(1u<<WD_SCALE_COUNT)-1;
    WdScaleChoice c=wd_scale_choice(640,360,&full,1,WD_COVER,all);
    CHECK(c.target==WD_SCALE_FHD && !c.original_fits && c.copy_fits);
    CHECK(wd_scale_choice(960,540,&full,1,WD_COVER,all).target==WD_SCALE_FHD);
    CHECK(wd_scale_choice(640,360,&wide,1,WD_COVER,all).target==WD_SCALE_UHD);
    CHECK(wd_scale_choice(640,360,&wide,1,WD_CONTAIN,all).target==WD_SCALE_FHD);
    CHECK(wd_scale_choice(640,360,&wide,1,WD_STRETCH,all).target==WD_SCALE_UHD);
    CHECK(wd_scale_choice(640,360,pair,2,WD_COVER,all).target==WD_SCALE_QHD);
    CHECK(wd_scale_choice(640,360,&vertical,1,WD_COVER,all).target==WD_SCALE_UHD);
    CHECK(wd_scale_choice(640,360,&vertical,1,WD_CONTAIN,all).target==WD_SCALE_HD);
    CHECK(wd_scale_choice(360,640,&vertical,1,WD_COVER,all).target==WD_SCALE_FHD);
    CHECK(wd_scale_choice(360,640,&full,1,WD_COVER,all).target==WD_SCALE_UHD);
    CHECK(wd_scale_choice(640,480,&full,1,WD_COVER,all).target==WD_SCALE_QHD);
    CHECK(wd_scale_choice(640,480,&full,1,WD_CONTAIN,all).target==WD_SCALE_FHD);
    CHECK(wd_scale_choice(640,480,&full,1,WD_CENTER,all).original_fits);
    c=wd_scale_choice(1920,1080,&full,1,WD_COVER,all);
    CHECK(c.target==WD_SCALE_QHD && c.original_fits && c.copy_fits);
    // 2x can be smaller than a preset, larger than 4K or the only option.
    c=wd_scale_choice(1000,600,&full,1,WD_COVER,all);
    CHECK(c.target==WD_SCALE_DOUBLE && !c.original_fits && c.copy_fits);
    WdRect large={0,0,4096,2160};
    c=wd_scale_choice(2048,1080,&large,1,WD_COVER,all);
    CHECK(c.target==WD_SCALE_DOUBLE && c.copy_fits);
    c=wd_scale_choice(640,360,&wide,1,WD_COVER,all&~(1u<<WD_SCALE_UHD));
    CHECK(c.target==WD_SCALE_QHD && !c.original_fits && !c.copy_fits);
    CHECK(wd_scale_choice(640,360,&full,1,WD_COVER,1).target==WD_SCALE_DOUBLE);
    CHECK(wd_scale_choice(640,360,&full,1,WD_COVER,0).target==WD_SCALE_COUNT);
    CHECK(wd_scale_choice(3840,2160,&full,1,WD_COVER,all).target==WD_SCALE_COUNT);
    CHECK(wd_scale_choice(641,360,&full,1,WD_COVER,all).target==WD_SCALE_COUNT);
    CHECK(wd_scale_choice(640,360,&full,1,WD_FIT_COUNT,all).target==WD_SCALE_COUNT);
    CHECK(wd_scale_choice(640,360,nullptr,1,WD_COVER,all).target==WD_SCALE_COUNT);
    CHECK(wd_scale_choice(640,360,pair,0,WD_COVER,all).target==WD_SCALE_COUNT);
    CHECK(wd_scale_choice(640,360,pair,WD_MAX_OUTPUTS+1,WD_COVER,all).target==WD_SCALE_COUNT);
    pair[1].w=0;
    CHECK(wd_scale_choice(640,360,pair,2,WD_COVER,all).target==WD_SCALE_COUNT);
    return 0;
}

// Repeating phases on both sides of the short-row boundary, padded inputs,
// both chroma channels and all sharpening settings. Fingerprint the entire
// result so a vectorized path cannot change rounding or read stale edges.
static int phases(bool extended)
{
    uint64_t check=0;
    uint32_t random=extended ? 0xf801239a : 0x5b4aa9d1;
    uint8_t input[144*36*3/2],storage[512*144*3/2+2];
    // Preserve the original fingerprint. Exercise additional sizes with
    // both exact and padded strides and watch both ends of the output.
    static const int ratios[2][3][2]={{{2,1},{3,1},{3,2}},{{4,1},{4,3},{3,1}}};
    for (int ratio=0;ratio<3;ratio++) for (int w=2;w<=128;w+=2) {
        int mul=ratios[extended][ratio][0],div=ratios[extended][ratio][1];
        if (w*mul%(2*div)) continue;
        int target=w*mul/div;
        int h=extended ? 6+6*((w/2)%6) : 2+2*(w%18);
        int lines=extended ? h*mul/div : 2*h;
        size_t length=(size_t)target*lines*3/2;
        for (int mode=0;mode<WD_DETAIL_COUNT;mode++) {
            WdUpscale *p=wd_upscale_new(w,h,target,lines,(WdDetail)mode);
            CHECK(p);
            for (int turn=0;turn<2;turn++) {
                int stride=extended && !turn ? w : w+11;
                for (int i=0;i<stride*h*3/2;i++) {
                    random=random*1664525u+1013904223u;
                    input[i]=(uint8_t)(random>>24);
                }
                storage[0]=storage[length+1]=0x57;
                CHECK(wd_upscale_nv12(p,input,input+stride*h,stride,storage+1,length));
                CHECK(storage[0]==0x57 && storage[length+1]==0x57);
                for (size_t i=1;i<=length;i++) check=check*257+storage[i];
            }
            wd_upscale_free(p);
        }
    }
    CHECK(check==(extended ? UINT64_C(0x61f1f0b07b06cb4a) : UINT64_C(0xdaa9ee3a4ae9b36a)));
    return 0;
}

// Every even tail length of the eight- and sixteen-component kernels.
// Allocate the exact planes so a sanitizer sees overreads of the last row.
static int tails(void)
{
    uint64_t check=0;
    uint32_t random=0xf537b08c;
    for (int w=8;w<=64;w+=2) for (int extra=2;extra<=32;extra+=2) {
        int h=6+extra,width=w+extra,height=h+8;
        size_t src=(size_t)w*h,dst=(size_t)width*height*3/2;
        uint8_t *y=malloc(src),*uv=malloc(src/2),*out=malloc(dst);
        WdUpscale *p=wd_upscale_new(w,h,width,height,(WdDetail)((w+extra)%WD_DETAIL_COUNT));
        CHECK(y && uv && out && p);
        for (size_t i=0;i<src;i++) {
            random=random*1664525u+1013904223u;
            y[i]=(uint8_t)(random>>24);
            if (i<src/2) uv[i]=(uint8_t)(random>>16);
        }
        CHECK(wd_upscale_nv12(p,y,uv,w,out,dst));
        for (size_t i=0;i<dst;i++) check=check*257+out[i];
        wd_upscale_free(p);
        free(out);
        free(uv);
        free(y);
    }
    CHECK(check==UINT64_C(0x942fccfc50e22cec));
    return 0;
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    int w,h;
    CHECK(!phases(false) && !phases(true) && !tails());
    CHECK(!choices());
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
    puts("NV12 dimensions, planar and interleaved YUV, rotation, 1854 phase checks, 464 tail checks, 399 padded frames and edges OK");
    return 0;
}
