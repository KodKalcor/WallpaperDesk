// Run with the two 320 x 180, 25 fps, 10 s clock fixtures. The binary
// reads raw pixels from the same off-line job used by the GTK editor.
#include "export.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"preview:%d: %s\n",__LINE__,#x); exit(1); } } while (0)

static unsigned marker(const uint32_t *frame,unsigned row)
{
    size_t base=(row ? 270 : 90)*640;
    unsigned number=0;
    for (unsigned col=0;col<10;col++) {
        unsigned value=frame[base+col*64+32]&255;
        CHECK(value<10 || value>245);
        if (!col) CHECK(value<10);
        else if (col==9) CHECK(value>245);
        else if (value>245) number|=1u<<(col-1);
        CHECK((frame[(360-1)*640-base+col*64+32]&255)<10);
    }
    return number;
}

static void test(const char *file,unsigned row)
{
    WdComparison *pair=malloc(sizeof(*pair));
    CHECK(pair);
    WdExport work={.input=file,.target=WD_SCALE_DOUBLE,.detail=WD_DETAIL_BALANCED,.comparison=pair};
    unsigned expected[]={38,125,213};
    for (int i=0;i<3;i++) {
        memset(pair,0x55,sizeof(*pair));
        work.sample=i;
        work.detail=(WdDetail)i;
        CHECK(wd_export(&work)==WD_EXPORT_READY && !work.cached && !work.path);
        CHECK(work.width==640 && work.height==360 && pair->width==640 && pair->height==360);
        CHECK(atomic_load(&work.permille)==1000);
        unsigned a=marker(pair->pixels[0],row),b=marker(pair->pixels[1],row);
        printf("Row %u, %d%%: frames %u / %u\n",row,15+35*i,a,b);
        CHECK(a==b && a==expected[i]);
        CHECK(memcmp(pair->pixels[0],pair->pixels[1],640*360*4)!=0);
        for (int layer=0;layer<2;layer++) {
            CHECK(pair->pixels[layer][640*360]==0x55555555);
            for (int k=0;k<640*360;k++) CHECK((pair->pixels[layer][k]>>24)==255);
        }
    }
    work.sample=3;
    CHECK(wd_export(&work)==WD_EXPORT_FRAME && !pair->width && !pair->height);
    work.sample=1;
    work.target=WD_SCALE_FHD;
    CHECK(wd_export(&work)==WD_EXPORT_READY && !work.path);
    CHECK(work.width==1920 && work.height==1080);
    CHECK(pair->width==WD_PATCH_WIDTH && pair->height==WD_PATCH_HEIGHT);
    CHECK(memcmp(pair->pixels[0],pair->pixels[1],WD_PATCH_AREA*4)!=0);
    work.target=WD_EXPORT_SCREEN;
    work.fit=WD_COVER;
    CHECK(wd_export(&work)==WD_EXPORT_NO_SCREEN && !pair->width && !pair->height);
    work.screen=wd_export_pixels(160,90,2);
    CHECK(wd_export(&work)==WD_EXPORT_FITS && !work.path && !pair->width);
    work.screen=wd_export_pixels(960,540,2);
    CHECK(wd_export(&work)==WD_EXPORT_READY && !work.path && work.width==1920 && work.height==1080);
    CHECK(work.target==WD_EXPORT_SCREEN);
    work.screen=wd_export_pixels(360,640,2);
    work.fit=WD_CONTAIN;
    CHECK(wd_export(&work)==WD_EXPORT_READY && !work.path && work.width==1280 && work.height==720);
    work.fit=WD_COVER;
    CHECK(wd_export(&work)==WD_EXPORT_READY && !work.path && work.width==2560 && work.height==1440);
    work.fit=WD_CENTER;
    CHECK(wd_export(&work)==WD_EXPORT_FITS && !work.path);
    work.fit=WD_STRETCH;
    work.screen=wd_export_pixels(1e40,1080,1);
    CHECK(wd_export(&work)==WD_EXPORT_NO_SCREEN && !work.path);
    work.target=WD_SCALE_DOUBLE;
    work.destination="invalid-preview.mp4";
    CHECK(wd_export(&work)==WD_EXPORT_FRAME && !work.path);
    work.destination=nullptr;
    atomic_store(&work.cancel,true);
    CHECK(wd_export(&work)==WD_EXPORT_CANCELLED && !work.path && !pair->width && !pair->height);
    free(pair);
}

int main(int argc,char **argv)
{
    CHECK(argc==3);
    test(argv[1],0);
    test(argv[2],1);
    puts("FFmpeg: three samples, two layers, central crop, padding, cancellation OK");
    return 0;
}
