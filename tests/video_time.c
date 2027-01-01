// Compare in-place and pending seeks with the decoder's own linear output.
// The fixture duration is independent of audio padding or the container.
#include "video.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"video-time:%d %s\n",__LINE__,#test); hr=E_FAIL; goto cleanup; } } while (0)
#define OK(call) do { hr=(call); if (FAILED(hr)) { fprintf(stderr,"video-time:%d %s: %08lx\n",__LINE__,#call,(DWORD)hr); goto cleanup; } } while (0)

enum { MAX_FRAMES=240, LOOPS=20 };

static HRESULT receive(WdVideo *video,bool pending,int64_t *at)
{
    for (unsigned i=0;i<MAX_FRAMES+8;i++) {
        HRESULT hr=pending ? S_OK : wd_video_request(video);
        if (FAILED(hr)) return hr;
        pending=false;
        if (WaitForSingleObject(wd_video_event(video),5000)!=WAIT_OBJECT_0) return E_FAIL;
        hr=wd_video_take(video,at);
        if (hr!=S_FALSE) return hr;
    }
    return WD_E_VIDEO;
}

static HRESULT signature(WdVideo *video,uint32_t *value)
{
    WdImage image={};
    HRESULT hr=wd_video_draw(video);
    if (SUCCEEDED(hr)) hr=wd_video_snapshot(video,&image);
    if (SUCCEEDED(hr)) {
        uint32_t sum=0;
        for (int i=0;i<image.w*image.h;i++) sum=sum*31+(image.pixels[i]&0xffffff);
        *value=sum;
    }
    wd_image_free(&image);
    return hr;
}

int wmain(int argc,WCHAR **argv)
{
    if (argc!=4) return 2;
    unsigned n=(unsigned)wcstoul(argv[2],nullptr,10);
    int64_t period=(int64_t)wcstoul(argv[3],nullptr,10)*WD_MS_100NS;
    if (n<2 || n>MAX_FRAMES || period<=0 || period>10*WD_SECOND) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    HRESULT hr=E_FAIL;
    WdSource *source=calloc(1,sizeof(*source));
    HANDLE file=INVALID_HANDLE_VALUE;
    WdVideo *video=nullptr;
    int64_t at=0,stamp[MAX_FRAMES+1]={},latest=0;
    uint32_t pixels[MAX_FRAMES]={};
    unsigned mismatches=0,tries=0;
    CHECK(source && GetFullPathNameW(argv[1],WD_PATH,source->path,nullptr));
    OK(wd_source_file(source,&file));
    CHECK(source->kind==WD_VIDEO);
    OK(wd_video_open(&video,file,source));
    OK(wd_video_target(video,nullptr,320,180,WD_STRETCH,0));
    for (unsigned i=0;i<=n*LOOPS;i++) {
        OK(receive(video,false,&at));
        unsigned frame=i%n,lap=i/n;
        CHECK(at>=0 && (!i || at>latest));
        if (!frame) CHECK(at==wd_video_epoch(video));
        if (!lap) {
            stamp[frame]=at;
            OK(signature(video,&pixels[frame]));
        }
        CHECK(llabs(at-wd_video_epoch(video)-stamp[frame])<=WD_MS_100NS/10);
        latest=at;
    }
    stamp[n]=period;
    CHECK(stamp[n]>stamp[n-1]);
    // Late and early in each interval, including the last one. Confirm the
    // next picture too, so seeking cannot consume a frame of the new scene.
    for (unsigned j=0;j<n*2;j++) {
        unsigned i=(j&1) ? n-1-j/2 : j/2;
        int64_t span=stamp[i+1]-stamp[i];
        int64_t target=stamp[i]+span*((j&1) ? 9 : 1)/10;
        bool pending=(j%3)==1;
        if (pending) OK(wd_video_request(video));
        OK(wd_video_jump(video,target));
        for (unsigned k=0;k<2;k++) {
            OK(receive(video,pending && !k,&at));
            uint32_t received;
            OK(signature(video,&received));
            if (llabs(at-stamp[i+k])>WD_MS_100NS/10 || received!=pixels[(i+k)%n] ||
                (!k && wd_video_frame_end(video)!=stamp[i+1])) {
                if (mismatches<4)
                    fprintf(stderr,"%.3f ms +%u expected %.3f got %.3f ms, pixels %s\n",
                            target/10000.0,k,stamp[i+k]/10000.0,at/10000.0,
                            received==pixels[(i+k)%n] ? "ok" : "differ");
                mismatches++;
            }
        }
        ++tries;
    }
    // Replace a queued picture, then a queued EOF, before asking for the
    // next read. Neither obsolete event may survive a second cover.
    for (unsigned i=0;i<3;i++) {
        unsigned frame=i==1 ? n-1 : 0;
        int64_t target=(stamp[frame]+stamp[frame+1])/2;
        OK(wd_video_jump(video,target));
        OK(receive(video,false,&at));
        CHECK(at==stamp[frame] && wd_video_frame_end(video)==stamp[frame+1]);
        uint32_t received;
        OK(signature(video,&received));
        CHECK(received==pixels[frame]);
    }
    // A catch-up across many loops must preserve the absolute clock and
    // deliver the successor of the requested frame exactly once.
    int64_t base=period*345;
    OK(wd_video_request(video));
    CHECK(wd_video_catch_up(video,base+(stamp[n-1]+period)/2,period));
    OK(receive(video,true,&at));
    CHECK(at==base+stamp[n-1] && wd_video_frame_end(video)==base+period);
    OK(receive(video,false,&at));
    CHECK(at==base+period);
    printf("%u frames, %u loops, expected %.3f ms, probed %.4f, drift %+.4f ms, %u seeks, %u mismatches\n",
           n,LOOPS,period/10000.0,source->duration/10000.0,(latest-LOOPS*period)/10000.0,tries,mismatches);
    CHECK(source->duration==period && latest==period*LOOPS && !mismatches);
cleanup:
    wd_video_close(video);
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    free(source);
    CoUninitialize();
    return FAILED(hr) ? 1 : 0;
}
