// Hardware integration test. tools/test-codecs.ps1 prepares the local fixtures.
#include "video.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"codecs:%d %s\n",__LINE__,#test); hr=E_FAIL; goto cleanup; } } while (0)
#define OK(call) do { hr=(call); if (FAILED(hr)) { fprintf(stderr,"codecs:%d %s: %08lx\n",__LINE__,#call,(DWORD)hr); goto cleanup; } } while (0)

static bool check_color(const WdImage *image,int x,int y,int r,int g,int b)
{
    if (!image->pixels || x<0 || y<0 || x>=image->w || y>=image->h) return false;
    uint32_t v=image->pixels[y*image->w+x];
    return abs((int)((v>>16)&255)-r)<=35 && abs((int)((v>>8)&255)-g)<=35 && abs((int)(v&255)-b)<=35;
}

int wmain(int argc,WCHAR **argv)
{
    static const WCHAR *const names[]={L"",L"h264",L"hevc",L"vp9",L"av1"};
    static_assert(WD_LEN(names)==WD_CODEC_COUNT);
    if (argc!=3) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    HRESULT hr=E_INVALIDARG;
    WdSource *source=calloc(1,sizeof(*source));
    HANDLE file=INVALID_HANDLE_VALUE;
    WdVideo *video=nullptr;
    WdGpuInfo gpu={};
    WdImage image={};
    CHECK(source && GetFullPathNameW(argv[1],WD_PATH,source->path,nullptr));
    OK(wd_source_file(source,&file));
    CHECK(source->kind==WD_VIDEO);
    OK(wd_video_open_on(&video,file,source,WD_GPU_DISPLAY,nullptr,&gpu));
    CHECK((unsigned)gpu.codec<WD_CODEC_COUNT && gpu.codec!=WD_CODEC_UNKNOWN);
    CHECK(!wcscmp(argv[2],names[gpu.codec]) && gpu.processor && gpu.configs[gpu.codec]);
    CHECK(source->width==640 && source->height==360);
    OK(wd_video_target(video,nullptr,640,360,WD_STRETCH,0));
    int64_t pts=0,last=-1,epoch=0;
    unsigned loops=0,count=0;
    while (count<110) {
        OK(wd_video_request(video));
        CHECK(WaitForSingleObject(wd_video_event(video),5000)==WAIT_OBJECT_0);
        OK(wd_video_take(video,&pts));
        if (hr==S_FALSE) continue;
        CHECK(pts>last);
        if (count) CHECK(pts-last>=40*WD_MS_100NS && pts-last<=43*WD_MS_100NS);
        last=pts;
        if (epoch!=wd_video_epoch(video)) {
            epoch=wd_video_epoch(video);
            loops++;
            CHECK(count==48*loops);
        }
        OK(wd_video_draw(video));
        if (count%48==0 || count%48==47) {
            OK(wd_video_snapshot(video,&image));
            CHECK(check_color(&image,50,100,255,0,0));
            CHECK(check_color(&image,600,100,0,0,255));
            CHECK(check_color(&image,320,357,255,255,255));
            CHECK(check_color(&image,50,344,255,0,0));
            wd_image_free(&image);
        }
        count++;
    }
    CHECK(loops==2);
    printf("%ls %ls: %u frames on NV12, %u loops, 640x360 active image OK\n",
           wd_file_label(argv[1]),names[gpu.codec],count,loops);
cleanup:
    wd_image_free(&image);
    wd_video_close(video);
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    free(source);
    CoUninitialize();
    return FAILED(hr) ? 1 : 0;
}
