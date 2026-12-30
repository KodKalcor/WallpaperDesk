#include "times.h"
#include "export.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr,"times:%d: %s\n",__LINE__,#condition); return 1; } } while (0)

// Stand-in for the optional probe. Repeated paths should be measured once.
static atomic_uint probes;
uint64_t wd_local_duration(const char *file,const atomic_bool *cancel)
{
    if (!file || atomic_load(cancel)) return 0;
    atomic_fetch_add(&probes,1);
    return 3456;
}

static uint64_t test_file(int fd,const char *path,const unsigned char *data,size_t bytes)
{
    if (ftruncate(fd,0) || pwrite(fd,data,bytes,0)!=(ssize_t)bytes) return UINT64_MAX;
    return wd_file_duration(path);
}

int main(int argc,char **argv)
{
    CHECK(argc==2 && wd_file_duration(argv[1])==10000);
    CHECK(!wd_file_duration(nullptr) && !wd_file_duration("./media.mp4"));
    CHECK(!wd_file_duration("/tmp") && !wd_file_duration("/dev/null"));
    char name[]="/tmp/wallpaperdesk-times-XXXXXX";
    int fd=mkstemp(name);
    CHECK(fd>=0);
    unsigned char mp4[]={
        0,0,0,8,'f','t','y','p',
        0,0,0,36,'m','o','o','v',0,0,0,28,'m','v','h','d',
        0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,90, 0,0,0,140
    };
    CHECK(test_file(fd,name,mp4,sizeof(mp4))==1556);
    for (size_t i=0;i<sizeof(mp4);i++) CHECK(!test_file(fd,name,mp4,i));
    mp4[39]=0;
    CHECK(!test_file(fd,name,mp4,sizeof(mp4)));
    mp4[39]=90;
    memset(mp4+40,255,4);
    CHECK(!test_file(fd,name,mp4,sizeof(mp4)));
    unsigned char mov[]={
        0,0,0,1,'m','o','o','v',0,0,0,0,0,0,0,56,
        0,0,0,0,'m','v','h','d',1,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
        0,1,0x86,0xa0, 0,0,0,1,0,0,0,0
    };
    CHECK(test_file(fd,name,mov,sizeof(mov))==42949673);
    mov[8]=0xff;
    CHECK(!test_file(fd,name,mov,sizeof(mov)));
    unsigned char webm[]={
        0x1a,0x45,0xdf,0xa3,0x80,0x18,0x53,0x80,0x67,0xff,
        0x15,0x49,0xa9,0x66,0x8e, 0x2a,0xd7,0xb1,0x83,0x1e,0x84,0x80,
        0x44,0x89,0x84,0x44,0x7a,0,0
    };
    CHECK(test_file(fd,name,webm,sizeof(webm))==2000);
    for (size_t i=0;i<sizeof(webm);i++) CHECK(!test_file(fd,name,webm,i));
    webm[25]=0x7f; webm[26]=0xff;
    CHECK(!test_file(fd,name,webm,sizeof(webm)));
    unsigned char mkv[]={
        0x1a,0x45,0xdf,0xa3,0x80,0x18,0x53,0x80,0x67,0x90,
        0x15,0x49,0xa9,0x66,0x8b,
        0x44,0x89,0x88,0x40,0x8f,0x40,0,0,0,0,0
    };
    CHECK(test_file(fd,name,mkv,sizeof(mkv))==1000);
    mkv[9]=0;
    CHECK(!test_file(fd,name,mkv,sizeof(mkv)));
    WdOptions o={};
    o.plan.deck.count=4;
    o.plan.paths[0]=o.plan.paths[1]=argv[1];
    o.plan.paths[2]=o.plan.paths[3]=name;
    o.video[0]=o.video[1]=o.video[2]=o.video[3]=true;
    WdLengths lengths={};
    wd_lengths_start(&lengths,&o,0);
    CHECK(!lengths.started);
    o.sync_hidden=true;
    wd_lengths_start(&lengths,&o,0);
    CHECK(lengths.started);
    for (int i=0;i<200 && !atomic_load(&lengths.durations[3]);i++)
        nanosleep(&(struct timespec){.tv_nsec=10000000},nullptr);
    wd_lengths_stop(&lengths);
    CHECK(!lengths.started && atomic_load(&probes)==1);
    CHECK(!lengths.durations[0] && lengths.durations[1]==10000);
    CHECK(lengths.durations[2]==3456 && lengths.durations[3]==3456);
    close(fd);
    unlink(name);
    puts("MP4, MOV, WebM, Matroska timing and background lookup OK");
    return 0;
}
