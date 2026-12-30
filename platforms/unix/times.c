#include "times.h"
#include "export.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Read container timing without starting the decoder. All reads are bounded
// and offset arithmetic is checked against the size of the opened file.
static bool read_at(int fd,uint64_t at,unsigned char *dest,size_t bytes)
{
    while (bytes) {
        ssize_t n=pread(fd,dest,bytes,(off_t)at);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return false;
        dest+=n;
        at+=(uint64_t)n;
        bytes-=(size_t)n;
    }
    return true;
}

static uint64_t number(const unsigned char *data,unsigned n)
{
    uint64_t value=0;
    for (unsigned i=0;i<n;i++) value=(value<<8)|data[i];
    return value;
}

static uint64_t movie_header(int fd,uint64_t end)
{
    unsigned char data[32];
    bool movie=false;
    uint64_t pos=0;
    for (int i=0;i<256 && pos<end && end-pos>=8;i++) {
        if (!read_at(fd,pos,data,8)) break;
        uint64_t length=number(data,4),header=8;
        if (length==1) {
            if (end-pos<16 || !read_at(fd,pos+8,data+8,8)) break;
            length=number(data+8,8);
            header=16;
        } else if (!length) length=end-pos;
        if (length<header || length>end-pos) break;
        if (!movie && !memcmp(data+4,"moov",4)) {
            movie=true;
            end=pos+length;
            pos+=header;
            continue;
        }
        if (movie && !memcmp(data+4,"mvhd",4)) {
            if (length-header<20 || !read_at(fd,pos+header,data,20) || data[0]>1) break;
            bool extended=data[0]==1;
            if (extended && (length-header<32 || !read_at(fd,pos+header+20,data+20,12))) break;
            uint64_t rate=number(data+(extended ? 20 : 12),4);
            uint64_t ticks=number(data+(extended ? 24 : 16),extended ? 8 : 4);
            if (!rate || ticks>86400*rate || (!extended && ticks==UINT32_MAX)) break;
            return (1000*ticks+rate/2)/rate;
        }
        pos+=length;
    }
    return 0;
}

static unsigned vint(const unsigned char *data,size_t size,uint64_t *value,bool strip)
{
    if (!size || !data[0]) return 0;
    unsigned n=1;
    while (!(data[0]&(0x80u>>(n-1)))) n++;
    if (n>size || n>(strip ? 8u : 4u)) return 0;
    *value=number(data,n);
    if (strip) *value&=(UINT64_C(1)<<(n*7))-1;
    return n;
}

static uint64_t segment_info(const unsigned char *data,size_t end)
{
    uint64_t ns=1000000;
    double duration=0;
    size_t pos=0;
    int level=0;
    for (int i=0;i<512 && pos<end;i++) {
        uint64_t id,length;
        unsigned n=vint(data+pos,end-pos,&id,false);
        if (!n) break;
        pos+=n;
        n=vint(data+pos,end-pos,&length,true);
        if (!n) break;
        pos+=n;
        if ((!level && id==0x18538067) || (level==1 && id==0x1549a966)) {
            if (length<end-pos) end=pos+(size_t)length;
            level++;
            continue;
        }
        if (length>end-pos) break;
        if (level==2 && id==0x2ad7b1 && length && length<=8)
            ns=number(data+pos,(unsigned)length);
        if (level==2 && id==0x4489) {
            if (length==4) {
                uint32_t bits=(uint32_t)number(data+pos,4);
                float value;
                memcpy(&value,&bits,sizeof(value));
                duration=value;
            } else if (length==8) {
                uint64_t bits=number(data+pos,8);
                memcpy(&duration,&bits,sizeof(duration));
            }
        }
        pos+=(size_t)length;
    }
    double ms=duration*(double)ns/1000000.;
    return ms>0 && ms<=WD_DAY ? (uint64_t)(ms+.5) : 0;
}

uint64_t wd_file_duration(const char *file)
{
    if (!file || file[0]!='/') return 0;
    int fd=open(file,O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) return 0;
    struct stat s;
    unsigned char head[8];
    uint64_t result=0;
    if (!fstat(fd,&s) && S_ISREG(s.st_mode) && s.st_size>=8 && read_at(fd,0,head,8)) {
        if (!memcmp(head+4,"ftyp",4) || !memcmp(head+4,"moov",4))
            result=movie_header(fd,(uint64_t)s.st_size);
        else if (number(head,4)==0x1a45dfa3) {
            size_t bytes=s.st_size>65536 ? 65536 : (size_t)s.st_size;
            unsigned char *data=malloc(bytes);
            if (data && read_at(fd,0,data,bytes)) result=segment_info(data,bytes);
            free(data);
        }
    }
    close(fd);
    return result;
}

static void *measure(void *context)
{
    WdLengths *store=context;
    for (unsigned i=0;i<store->count && !atomic_load(&store->cancel);i++) {
        const char *path=store->path[i];
        if (!path) continue;
        unsigned ms=0;
        for (unsigned k=0;k<i;k++) if (store->path[k] && !strcmp(path,store->path[k])) {
            ms=atomic_load(&store->durations[k]);
            break;
        }
        if (!ms) ms=(unsigned)wd_file_duration(path);
        if (!ms) ms=(unsigned)wd_local_duration(path,&store->cancel);
        atomic_store(&store->durations[i],ms);
    }
    return nullptr;
}

void wd_lengths_start(WdLengths *store,const WdOptions *o,int current)
{
    if (store->started || !o->sync_hidden || o->plan.deck.count<2) return;
    store->count=o->plan.deck.count;
    bool need=false;
    for (unsigned i=0;i<store->count;i++) {
        if (o->video[i] && (int)i!=current && o->plan.paths[i]) {
            store->path[i]=o->plan.paths[i];
            need=true;
        }
    }
    if (!need) return;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)) return;
    pthread_attr_setstacksize(&attr,512*1024);
    store->started=!pthread_create(&store->thread,&attr,measure,store);
    pthread_attr_destroy(&attr);
}

void wd_lengths_stop(WdLengths *store)
{
    if (!store->started) return;
    atomic_store(&store->cancel,true);
    pthread_join(store->thread,nullptr);
    store->started=false;
}
