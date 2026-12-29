#include "video.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"panels:%d %s\n",__LINE__,#test); hr=E_FAIL; goto cleanup; } } while (0)
#define OK(call) do { hr=(call); if (FAILED(hr)) { fprintf(stderr,"panels:%d %s: %08lx\n",__LINE__,#call,(DWORD)hr); goto cleanup; } } while (0)

static bool color(const WdImage *image,int x,int y,int r,int g,int b)
{
    if (!image->pixels || x<0 || y<0 || x>=image->w || y>=image->h) return false;
    uint32_t v=image->pixels[y*image->w+x];
    return abs((int)((v>>16)&255)-r)<=28 && abs((int)((v>>8)&255)-g)<=28 && abs((int)(v&255)-b)<=28;
}

int wmain(int argc,WCHAR **argv)
{
    if (argc!=2) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    HRESULT hr=E_INVALIDARG;
    WdVideo *video=nullptr;
    WdSource *source=calloc(1,sizeof(*source));
    HANDLE file=INVALID_HANDLE_VALUE;
    WdRect left={-320,-40,320,320},right={0,-40,320,320},both={-320,-40,640,320};
    WdImage a={},b={},full={},blank={};
    CHECK(source && GetFullPathNameW(argv[1],WD_PATH,source->path,nullptr));
    OK(wd_source_file(source,&file));
    OK(wd_video_open(&video,file,source));
    CHECK(source->width==640 && source->height==320);
    OK(wd_video_panel(video,0,nullptr,both,left,WD_COVER,0));
    OK(wd_video_panel(video,2,nullptr,both,right,WD_COVER,0));
    OK(wd_video_panel(video,5,nullptr,left,left,WD_STRETCH,0));
    WdRect wide={-320,-40,2880,320};
    OK(wd_video_panel(video,7,nullptr,wide,left,WD_CENTER,RGB(0,255,0)));
    CHECK(FAILED(wd_video_panel(video,7,nullptr,both,right,WD_CONTAIN,0)));
    CHECK(FAILED(wd_video_panel(video,8,nullptr,both,right,WD_CONTAIN,0)));
    int64_t pts=0,last=-1;
    unsigned count=0;
    while (count<90) {
        OK(wd_video_request(video));
        CHECK(WaitForSingleObject(wd_video_event(video),4000)==WAIT_OBJECT_0);
        OK(wd_video_take(video,&pts));
        if (hr==S_FALSE) continue;
        CHECK(pts>last);
        last=pts;
        if (count==12) wd_video_detach(video,2);
        if (count==54) OK(wd_video_panel(video,2,nullptr,both,right,WD_COVER,0));
        unsigned mask=(1u<<0)|(1u<<5)|(1u<<7);
        if (count<12 || count>=54) mask|=1u<<2;
        OK(wd_video_present(video,mask));
        if (count==0 || count==54 || count==89) {
            OK(wd_video_capture(video,0,&a));
            OK(wd_video_capture(video,2,&b));
            OK(wd_video_capture(video,5,&full));
            OK(wd_video_capture(video,7,&blank));
            CHECK(color(&a,315,159,255,0,0) && color(&b,5,159,0,0,255));
            CHECK(color(&full,70,159,255,0,0) && color(&full,258,159,0,0,255));
            CHECK(color(&blank,160,159,0,255,0));
            wd_image_free(&a);
            wd_image_free(&b);
            wd_image_free(&full);
            wd_image_free(&blank);
        }
        count++;
    }
    CHECK(FAILED(wd_video_present(video,1u<<4)) && wd_video_epoch(video)>0);
    printf("90 NV12 frames, one decoder, two crops, duplicate, matte, detach and rejoin OK\n");
    hr=S_OK;
cleanup:
    wd_image_free(&a);
    wd_image_free(&b);
    wd_image_free(&full);
    wd_image_free(&blank);
    wd_video_close(video);
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    free(source);
    CoUninitialize();
    return FAILED(hr);
}
