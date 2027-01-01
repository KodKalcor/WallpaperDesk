// Read the actual mixer output into memory. This test never opens an audio
// endpoint. Including the implementation keeps its private helpers local.
#include "../src/audio.c"
#include <stdio.h>
#include <math.h>

enum { SECONDS=10, BLOCK_MS=80, LIMIT_MS=140, CHECKS=48 };

// A repeatable broadband test sequence, held for about 250 us per value.
// The sample at a given instant is independent of decoder timestamps.
static int16_t *reference(unsigned rate)
{
    int16_t *wave=calloc(SECONDS*rate,sizeof(*wave));
    if (!wave) return nullptr;
    uint32_t step=12345;
    for (unsigned i=0;i<SECONDS*rate;i++) {
        if (!(i%(rate/4000))) step=1664525u*step+1013904223u;
        wave[i]=(int16_t)(((int)(step>>16)-32768)/2);
    }
    return wave;
}

static double correlation(const int16_t *wave,const Stream *s,unsigned stride)
{
    int64_t xx=0,yy=0,xy=0;
    for (unsigned i=0;i<s->frames;i+=stride) {
        int64_t x=wave[i],y=s->block[i*s->channels];
        xx+=x*x;
        yy+=y*y;
        xy+=x*y;
    }
    if (!xx || !yy) return 0;
    return xy/sqrt((double)xx*(double)yy);
}

static int match(const int16_t *wave,const Stream *s,double *score)
{
    int found=0,radius=(int)s->rate*LIMIT_MS/1000;
    *score=-1;
    for (int i=-radius;i<=radius;i+=4) {
        double fit=correlation(wave+i,s,13);
        if (fit>*score) { *score=fit; found=i; }
    }
    int coarse=found;
    *score=-1;
    for (int i=coarse-5;i<=coarse+5;i++) {
        double fit=correlation(wave+i,s,1);
        if (fit>*score) { *score=fit; found=i; }
    }
    return found;
}

#define OK(call) do { HRESULT result=(call); if (result!=S_OK) { \
    fprintf(stderr,"pcm:%d %s: %08lx\n",__LINE__,#call,(DWORD)result);goto done; } } while (0)

static bool check(HANDLE file,int rate,bool gap,bool edited)
{
    bool ok=false;
    Stream s={};
    WdChannel channel={};
    WdAudio audio={.shared=&channel,.requested=100};
    int16_t *wave=reference(rate);
    OK(decoder(&s,file));
    if (!wave || s.rate!=(unsigned)rate || !s.channels || s.channels>2) goto done;
    s.frames=s.rate*BLOCK_MS/1000;
    s.block=calloc(s.frames*s.channels,sizeof(*s.block));
    if (!s.block) goto done;
    if (edited) {
        if (s.edit.skip!=1024 || s.edit.duration!=s.rate*SECONDS) goto done;
        // Check the first block without seeking. Keep reading through the
        // full recording, including the final partial AAC packet.
        double weakest=1;
        for (int ms=0;ms<SECONDS*1000;ms+=BLOCK_MS) {
            OK(mix(&s,&audio,s.frames,ms*WD_MS_100NS));
            double quality=correlation(wave+ms*rate/1000,&s,1);
            if (quality<weakest) weakest=quality;
        }
        OK(mix(&s,&audio,s.frames,SECONDS*WD_SECOND));
        for (unsigned j=0;j<s.frames*s.channels;j++) if (s.block[j]) goto done;
        printf("AAC continuous, %u samples per channel, min correlation %.3f, zero padding after edit\n",
               SECONDS*s.rate,weakest);
        if (weakest<.90) goto done;
    }
    if (gap) {
        // The fixture omits packets around 2.5 seconds. Cross both
        // boundaries in one read sequence, then seek into the gap directly.
        OK(seek(&s,2300*WD_MS_100NS));
        for (int i=0;i<8;i++) {
            OK(mix(&s,&audio,s.frames,(2300+i*BLOCK_MS)*WD_MS_100NS));
            int64_t level=0;
            for (unsigned j=0;j<s.frames;j++) level+=abs(s.block[j*s.channels]);
            if ((i==0 || i==7) && level<s.frames*100) goto done;
            if ((i==3 || i==4) && level) goto done;
        }
        OK(seek(&s,2540*WD_MS_100NS));
        OK(mix(&s,&audio,s.frames,2540*WD_MS_100NS));
        for (unsigned j=0;j<s.frames*s.channels;j++) if (s.block[j]) goto done;
        puts("PCM before, during and after a real packet gap OK");
        ok=true;
        goto done;
    }
    double weakest=1,low=LIMIT_MS,high=-LIMIT_MS;
    unsigned longest=0,zeros=0;
    for (int i=0;i<CHECKS;i++) {
        int ms=280+(i*5843)%9400;
        OK(seek(&s,ms*WD_MS_100NS));
        OK(mix(&s,&audio,s.frames,ms*WD_MS_100NS));
        unsigned run=0;
        for (unsigned j=0;j<s.frames;j++) {
            run=s.block[j*s.channels] ? 0 : run+1;
            if (run>longest) longest=run;
            if (run) zeros++;
        }
        double quality;
        int offset=match(wave+ms*rate/1000,&s,&quality);
        double error=1000.*offset/rate;
        if (quality<weakest) weakest=quality;
        if (error<low) low=error;
        if (error>high) high=error;
        if (quality<.85 || fabs(error)>30)
            fprintf(stderr,"  seek %d ms, error %+.3f ms, correlation %.3f\n",ms,error,quality);
    }
    printf("PCM %d Hz, %u ch, %d seeks: error %+.3f to %+.3f ms, min correlation %.3f\n",
           rate,s.channels,CHECKS,low,high,weakest);
    printf("  %u zero samples, longest run %u, %u samples examined\n",zeros,longest,CHECKS*s.frames);
    ok=weakest>=.85 && low>=-30 && high<=30 && high-low<=1 && longest<4;
    if (edited) ok=ok && weakest>=.95 && low==0 && high==0;
done:
    close_stream(&s);
    free(wave);
    return ok;
}

static bool timeline(unsigned rate)
{
    bool ok=false;
    IMFSample *sample=nullptr;
    OK(MFCreateSample(&sample));
    WdPcmClock clock={};
    int64_t total=(int64_t)rate*3600;
    for (int64_t n=0;n<total;) {
        int64_t packet=n%13 ? 1024 : 128;
        unsigned frames=(unsigned)(n+packet>total ? total-n : packet);
        int64_t rounded=(n*1000+rate/2)/rate*WD_MS_100NS;
        int64_t at=wd_pcm_packet(&clock,sample,rounded,rate,frames);
        if (at!=(n*WD_SECOND+rate/2)/rate) goto done;
        n+=frames;
    }
    if (clock.next!=3600*WD_SECOND) goto done;
    int64_t gap=clock.next+15*WD_MS_100NS;
    if (wd_pcm_packet(&clock,sample,gap,rate,1024)!=gap) goto done;
    OK(IMFSample_SetUINT32(sample,&MFSampleExtension_Discontinuity,TRUE));
    gap=clock.next+WD_MS_100NS/2;
    if (wd_pcm_packet(&clock,sample,gap,rate,1024)!=gap) goto done;
    printf("PCM %u Hz: one hour of rounded timestamps, packet gap and discontinuity OK\n",rate);
    ok=true;
done:
    WD_RELEASE_COM(sample);
    return ok;
}

int wmain(int argc,WCHAR **argv)
{
    if (argc==2 && !wcscmp(argv[1],L"--timeline")) {
        if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
        bool ok=false;
        if (SUCCEEDED(MFStartup(MF_VERSION,MFSTARTUP_LITE))) {
            ok=timeline(8000) && timeline(44100) && timeline(48000) && timeline(96000);
            MFShutdown();
        }
        CoUninitialize();
        return ok ? 0 : 1;
    }
    if (argc!=4) return 2;
    int rate=_wtoi(argv[2]);
    if (rate!=44100 && rate!=48000) return 2;
    if (!wcscmp(argv[1],L"--create")) {
        int16_t *wave=reference(rate);
        if (!wave) return 1;
        HANDLE out=CreateFileW(argv[3],GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        DWORD length=sizeof(*wave)*SECONDS*rate,written=0;
        bool ok=out!=INVALID_HANDLE_VALUE && WriteFile(out,wave,length,&written,nullptr) && written==length;
        if (out!=INVALID_HANDLE_VALUE) CloseHandle(out);
        free(wave);
        return ok ? 0 : 1;
    }
    bool gap=!wcscmp(argv[1],L"--gap");
    bool edited=!wcscmp(argv[1],L"--aac-edit");
    if (!gap && !edited && wcscmp(argv[1],L"--check")) return 2;
    wd_initialize();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    bool ok=false;
    if (SUCCEEDED(MFStartup(MF_VERSION,MFSTARTUP_LITE))) {
        HANDLE file=CreateFileW(argv[3],GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
                                nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file!=INVALID_HANDLE_VALUE) {
            ok=check(file,rate,gap,edited);
            CloseHandle(file);
        }
        MFShutdown();
    }
    CoUninitialize();
    return ok ? 0 : 1;
}
