// Hardware-only diagnostic for tools/test-clock.ps1. Read the actual
// video processor result, independently of the timestamps from Media Foundation.
#include "video.h"
#include <stdio.h>
#include <stdlib.h>

enum { WIDTH=320, HEIGHT=180, PERIOD=40, FRAMES=250 };

static int visible(const WdImage *image,int row)
{
    if (!image->pixels || image->w!=WIDTH || image->h!=HEIGHT) return -1;
    const uint32_t *p=image->pixels+(45+row*90)*WIDTH+16;
    int number=0;
    for (int i=0;i<10;i++) {
        unsigned gray=p[i*32]&255;
        if (gray>35 && gray<220) return -1;
        if (gray>127) number|=1<<i;
    }
    if (!number) return -2;
    if ((number&513)!=512) return -1;
    return (number>>1)&255;
}

#define OK(call) do { hr=(call); if (FAILED(hr)) { fprintf(stderr,"frames:%d %s: %08lx\n",__LINE__,#call,(DWORD)hr); goto cleanup; } } while (0)
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"frames:%d %s\n",__LINE__,#x); hr=E_FAIL; goto cleanup; } } while (0)

int wmain(int argc,WCHAR **argv)
{
    if (argc!=4 || (wcscmp(argv[2],L"0") && wcscmp(argv[2],L"1"))) return 2;
    unsigned seeks=(unsigned)wcstoul(argv[3],nullptr,10);
    if (!seeks || seeks>FRAMES*2) return 2;
    int row=argv[2][0]-L'0';
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    HRESULT hr=E_FAIL;
    WdSource *source=calloc(1,sizeof(*source));
    HANDLE file=INVALID_HANDLE_VALUE;
    WdVideo *video=nullptr;
    WdGpuInfo gpu={};
    WdImage image={};
    CHECK(source && GetFullPathNameW(argv[1],WD_PATH,source->path,nullptr));
    OK(wd_source_file(source,&file));
    CHECK(source->kind==WD_VIDEO);
    OK(wd_video_open_on(&video,file,source,WD_GPU_DISPLAY,nullptr,&gpu));
    static const char *const codec[]={"","H.264","HEVC","VP9","AV1"};
    static_assert(WD_LEN(codec)==WD_CODEC_COUNT);
    CHECK(gpu.processor && gpu.codec!=WD_CODEC_UNKNOWN && (unsigned)gpu.codec<WD_CODEC_COUNT);
    OK(wd_video_target(video,nullptr,WIDTH,HEIGHT,WD_STRETCH,0));
    int64_t pts=0;
    for (unsigned n=0;n<FRAMES+seeks;n++) {
        bool jump=n>=FRAMES;
        unsigned trial=jump ? n-FRAMES : 0;
        // Walk all frames in a different order. Alternate between a
        // request in flight and an idle reader, at both ends of a frame.
        unsigned index=jump ? ((trial/2)*173+249)%FRAMES : n;
        unsigned ms=index*PERIOD+(trial&1 ? PERIOD-1 : 0);
        bool pending=jump && ((trial+trial/2)&1);
        if (pending) OK(wd_video_request(video));
        if (jump) OK(wd_video_jump(video,(int64_t)ms*WD_MS_100NS));
        unsigned reads=0;
        do {
            CHECK(++reads<=FRAMES+2);
            if (!pending) OK(wd_video_request(video));
            pending=false;
            CHECK(WaitForSingleObject(wd_video_event(video),5000)==WAIT_OBJECT_0);
            OK(wd_video_take(video,&pts));
        } while (hr==S_FALSE);
        OK(wd_video_draw(video));
        OK(wd_video_snapshot(video,&image));
        int actual=visible(&image,row);
        int64_t position=wd_video_position(video);
        if (actual!=(int)index || llabs(position-index*PERIOD*WD_MS_100NS)>WD_MS_100NS)
            fprintf(stderr,"At %u ms expected frame %u, image ID %d, reported time %.3f ms\n",
                    ms,index,actual,(double)position/WD_MS_100NS);
        CHECK(actual==(int)index && visible(&image,1-row)==-2);
        CHECK(llabs(position-index*PERIOD*WD_MS_100NS)<=WD_MS_100NS);
        wd_image_free(&image);
    }
    printf("%s row %d %dx%d: all %d frame IDs and %u seeks match the rendered image\n",
           codec[gpu.codec],row,source->width,source->height,FRAMES,seeks);
cleanup:
    wd_image_free(&image);
    wd_video_close(video);
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    free(source);
    CoUninitialize();
    return FAILED(hr) ? 1 : 0;
}
