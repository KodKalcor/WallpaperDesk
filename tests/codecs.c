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
    int64_t pts=0,last=-1,epoch=0,saved=-1;
    WdCadence cadence={};
    unsigned loops=0,count=0;
    while (count<48*8+2) {
        OK(wd_video_request(video));
        CHECK(WaitForSingleObject(wd_video_event(video),5000)==WAIT_OBJECT_0);
        OK(wd_video_take(video,&pts));
        if (hr==S_FALSE) continue;
        CHECK(pts>last);
        CHECK(wd_frame_due(pts,24,&cadence));
        if (count) CHECK(pts-last>=40*WD_MS_100NS && pts-last<=43*WD_MS_100NS);
        last=pts;
        if (epoch!=wd_video_epoch(video)) {
            epoch=wd_video_epoch(video);
            loops++;
            CHECK(count==48*loops);
            CHECK(llabs(epoch-2*WD_SECOND*loops)<=WD_MS_100NS);
        }
        OK(wd_video_draw(video));
        if (count==48+31) saved=wd_video_position(video);
        if (count%48==0 || count%48==47) {
            OK(wd_video_snapshot(video,&image));
            CHECK(check_color(&image,50,100,255,0,0));
            CHECK(check_color(&image,600,100,0,0,255));
            CHECK(check_color(&image,320,357,255,255,255));
            CHECK(check_color(&image,50,344,255,0,0));
            CHECK(check_color(&image,290,100,255,count%48==0 ? 255 : 0,0));
            wd_image_free(&image);
        }
        count++;
    }
    CHECK(loops==8);
    CHECK(saved>WD_SECOND && saved<2*WD_SECOND);
    wd_video_close(video);
    video=nullptr;
    CloseHandle(file);
    file=INVALID_HANDLE_VALUE;
    OK(wd_source_file(source,&file));
    OK(wd_video_open_on(&video,file,source,WD_GPU_DISPLAY,nullptr,&gpu));
    CHECK(wd_video_resume(video,-1)==E_INVALIDARG);
    CHECK(wd_video_resume(video,saved)==S_OK);
    OK(wd_video_target(video,nullptr,640,360,WD_STRETCH,0));
    last=-1;
    for (unsigned frame=31;frame<=50;) {
        OK(wd_video_request(video));
        CHECK(WaitForSingleObject(wd_video_event(video),5000)==WAIT_OBJECT_0);
        OK(wd_video_take(video,&pts));
        if (hr==S_FALSE) continue;
        if (last<0) CHECK(llabs(wd_video_position(video)-saved)<=WD_MS_100NS);
        else CHECK(pts-last>=40*WD_MS_100NS && pts-last<=43*WD_MS_100NS);
        CHECK((wd_video_epoch(video)>0)==(frame>=48));
        last=pts;
        OK(wd_video_draw(video));
        if (frame==31 || frame==48) {
            OK(wd_video_snapshot(video,&image));
            CHECK(check_color(&image,290,100,255,frame==48 ? 255 : 0,0));
            wd_image_free(&image);
        }
        frame++;
    }
    // Alternate direct seeks and seeks queued with a sample in flight. The
    // yellow marker disappears precisely at 1 s. The last display interval
    // must not wrap to the first sample prematurely.
    static const unsigned offsets[]={0,1510,745,1021,998,1995,740,0,1984};
    CHECK(wd_video_jump(video,-1)==E_INVALIDARG);
    for (unsigned i=0;i<WD_LEN(offsets);i++) {
        bool pending=(i&1)!=0;
        if (pending) OK(wd_video_request(video));
        OK(wd_video_jump(video,(int64_t)offsets[i]*WD_MS_100NS));
        unsigned reads=0;
        do {
            CHECK(++reads<=65);
            if (!pending) OK(wd_video_request(video));
            pending=false;
            CHECK(WaitForSingleObject(wd_video_event(video),3000)==WAIT_OBJECT_0);
            OK(wd_video_take(video,&pts));
        } while (hr==S_FALSE);
        int64_t actual=wd_video_position(video)/WD_MS_100NS;
        if (llabs(actual-offsets[i])>44 || (actual<1000)!=(offsets[i]<1000))
            fprintf(stderr,"Wanted %u ms, got %lld ms\n",offsets[i],actual);
        CHECK(llabs(actual-offsets[i])<=44 && wd_video_epoch(video)==0);
        OK(wd_video_draw(video));
        OK(wd_video_snapshot(video,&image));
        CHECK(check_color(&image,290,100,255,offsets[i]<1000 ? 255 : 0,0));
        wd_image_free(&image);
    }
    printf("%ls %ls: %u frames on NV12, %u loops, 640x360, 9 in-place seeks, resume %lld ms OK\n",
           wd_file_label(argv[1]),names[gpu.codec],count,loops,(long long)(saved/WD_MS_100NS));
cleanup:
    wd_image_free(&image);
    wd_video_close(video);
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    free(source);
    CoUninitialize();
    return FAILED(hr) ? 1 : 0;
}
