#include "video.h"
#include <stdio.h>
#include <stdlib.h>
#include <psapi.h>

static void memory(const char *point)
{
    PROCESS_MEMORY_COUNTERS_EX info={.cb=sizeof(info)};
    if (GetProcessMemoryInfo(GetCurrentProcess(),(PROCESS_MEMORY_COUNTERS *)&info,sizeof(info)))
        printf("%s: private %.1f MiB, working %.1f MiB\n",point,info.PrivateUsage/1048576.,info.WorkingSetSize/1048576.);
}

#define OK(call) do { hr=(call); if (FAILED(hr)) { fprintf(stderr, "line %d %s: %08lx\n",__LINE__,#call,(DWORD)hr); goto cleanup; } } while (0)
int wmain(int argc, WCHAR **argv)
{
    if (argc<2) return 2;
    wd_initialize();
    int64_t start=wd_clock();
    int n=0;
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    HRESULT hr=E_INVALIDARG;
    WdSource *s=calloc(1,sizeof(*s));
    HANDLE file=INVALID_HANDLE_VALUE;
    WdVideo *video=nullptr;
    WdImage image={};
    if (!s || !GetFullPathNameW(argv[1],WD_PATH,s->path,nullptr)) goto cleanup;
    OK(wd_source_file(s,&file));
    memory("Start");
    OK(wd_video_open(&video,file,s));
    memory("Reader");
    printf("open %.1f ms %dx%d %.3f fps %.3f s\n",(wd_clock()-start)/1e4,
           s->width,s->height,s->fps1000/1000.,s->duration/1e7);
    OK(wd_video_target(video,nullptr,640,360,WD_CONTAIN,0));
    memory("Processor");
    int64_t last=-1,pts=0;
    int frames=argc>3 ? _wtoi(argv[3]) : 135;
    while (n<frames) {
        OK(wd_video_request(video));
        if (WaitForSingleObject(wd_video_event(video),4000)!=WAIT_OBJECT_0) {
            hr=WD_E_TIMEOUT;
            goto cleanup;
        }
        OK(wd_video_take(video,&pts));
        if (hr==S_FALSE) continue;
        if (pts<=last) { hr=E_FAIL; goto cleanup; }
        last=pts;
        if (!n) memory("NV12");
        OK(wd_video_draw(video));
        if (n++==0) {
            printf("first NV12 decoder surface %.1f ms\n",(wd_clock()-start)/1e4);
            OK(wd_video_snapshot(video,&image));
            if (argc>2) OK(wd_image_save(&image,argv[2]));
        }
    }
    memory("Last");
    printf("%d frames, last pts %.4f, time %.1f ms\n",n,last/1e7,(wd_clock()-start)/1e4);
cleanup:
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    if (FAILED(hr)) fprintf(stderr,"HRESULT %08lx after %d frames\n",(DWORD)hr,n);
    wd_image_free(&image);
    wd_video_close(video);
    memory("Closed");
    free(s);
    CoUninitialize();
    return FAILED(hr);
}
