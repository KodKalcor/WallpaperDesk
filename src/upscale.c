#include "upscale.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// Build the same integer kernels twice on x86. Some cross toolchains
// supply a permanently empty __cpu_model, even on an AVX2 machine.
// Check the local CPU and the OS save mask once when creating the plan.
#if defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__)) && !defined(WD_BASELINE_SCALE)
#include <cpuid.h>
#define WD_VECTOR_SCALE 1
#define KERNEL [[gnu::always_inline]] static inline

[[gnu::target("xsave")]] static bool ymm_enabled(void)
{
    return (__builtin_ia32_xgetbv(0)&6)==6;
}

static bool avx2_available(void)
{
    unsigned a,b,c,d;
    const unsigned state=bit_XSAVE|bit_OSXSAVE|bit_AVX;
    return __get_cpuid(1,&a,&b,&c,&d) && (c&state)==state &&
           __get_cpuid_count(7,0,&a,&b,&c,&d) && (b&bit_AVX2) && ymm_enabled();
}
#else
#define KERNEL static inline
#endif

// A six-tap separable Lanczos filter. Coordinates and normalized Q12 weights
// are computed once per job. Signed Q4 intermediate rows retain undershoot
// until after the vertical pass. Memory use is independent of clip length.
enum { TAPS=6, ONE=4096 };
typedef struct {
    uint16_t at[TAPS];
    int16_t coefficient[TAPS];
} Kernel;

typedef struct {
    Kernel *horizontal,*vertical;
} Filter;

typedef struct { uint8_t low,high; } Bounds;

struct WdUpscale {
    Filter luma,chroma;
    int16_t *rows;
    uint8_t *lines;
    uint16_t *index;
    Bounds *cells,*bounds;
    int w,h,width,height;
    WdDetail detail;
    bool avx2;
};

bool wd_upscale_uses_avx2(const WdUpscale *p)
{
    return p && p->avx2;
}

static bool valid(int w,int h)
{
    return w>=2 && h>=2 && w<=4096 && h<=4096 && !((w|h)&1) && w*h<=4096*2160;
}

bool wd_nv12_planes(WdPlane planes[3],int w,int h,uint8_t *packed,size_t bytes,bool to_packed)
{
    if (!planes || !packed || !valid(w,h) || bytes<(size_t)w*h*3/2) return false;
    // Validate every plane before touching any output. Do not multiply a
    // caller-supplied stride by the height until it is known to fit.
    for (int c=0;c<3;c++) {
        WdPlane p=planes[c];
        if (!p.data || p.pixel<1 || p.pixel>(c ? 2u : 1u)) return false;
        size_t last=((c ? w/2 : w)-1)*p.pixel+1;
        if (p.row<last || p.bytes<last ||
            (size_t)((c ? h/2 : h)-1)>(p.bytes-last)/p.row) return false;
    }
    for (int c=0;c<3;c++) {
        WdPlane p=planes[c];
        int cols=c ? w/2 : w,rows=c ? h/2 : h;
        size_t start=c ? (size_t)w*h+(c-1) : 0;
        for (int y=0;y<rows;y++) {
            uint8_t *a=p.data+y*p.row,*b=packed+start+y*w;
            if (!c) {
                if (to_packed) memcpy(b,a,w);
                else memcpy(a,b,w);
            } else if (to_packed) {
                for (int x=0;x<cols;x++) b[2*x]=a[x*p.pixel];
            } else {
                for (int x=0;x<cols;x++) a[x*p.pixel]=b[2*x];
            }
        }
    }
    return true;
}

bool wd_scale_dimensions(int w,int h,WdScaleTarget target,int *width,int *height)
{
    if (!width || !height || !valid(w,h) || (unsigned)target>=WD_SCALE_COUNT) return false;
    int x=w*2,y=h*2;
    if (target!=WD_SCALE_DOUBLE) {
        const int lines[]={0,720,1080,1440,2160};
        int hi=lines[target],lo=hi*16/9;
        int max_w=w>=h ? lo : hi,max_h=w>=h ? hi : lo;
        if (w*max_h>=h*max_w) {
            x=max_w;
            y=2*((h*max_w+w)/(2*w));
        } else {
            y=max_h;
            x=2*((w*max_h+h)/(2*h));
        }
    }
    if (!valid(x,y) || x<=w || y<=h) return false;
    *width=x;
    *height=y;
    return true;
}

static double sinc(double x)
{
    if (fabs(x)<1e-10) return 1;
    double angle=3.14159265358979323846*x;
    return sin(angle)/angle;
}

static Kernel *coefficients(int source,int target)
{
    Kernel *out=malloc((size_t)target*sizeof(*out));
    if (!out) return nullptr;
    for (int i=0;i<target;i++) {
        double center=(i+0.5)*source/target-0.5;
        int base=(int)floor(center)-2;
        double weights[TAPS],sum=0;
        for (int j=0;j<TAPS;j++) {
            int k=base+j;
            out[i].at[j]=(uint16_t)(k<0 ? 0 : k>=source ? source-1 : k);
            double distance=k-center;
            weights[j]=sinc(distance)*sinc(distance/3.0);
            sum+=weights[j];
        }
        int remaining=ONE;
        for (int j=0;j<TAPS;j++) {
            int value=(int)lround(weights[j]*ONE/sum);
            out[i].coefficient[j]=(int16_t)value;
            remaining-=value;
        }
        // Exactly preserve solid areas and neutral chroma.
        out[i].coefficient[2]+=(int16_t)remaining;
    }
    return out;
}

void wd_upscale_free(WdUpscale *p)
{
    if (!p) return;
    free(p->luma.horizontal);
    free(p->luma.vertical);
    free(p->chroma.horizontal);
    free(p->chroma.vertical);
    free(p->rows);
    free(p->lines);
    free(p->index);
    free(p->cells);
    free(p->bounds);
    free(p);
}

WdUpscale *wd_upscale_new(int w,int h,int width,int height,WdDetail detail)
{
    if (!valid(w,h) || !valid(width,height) || width<=w || height<=h ||
        (unsigned)detail>=WD_DETAIL_COUNT) return nullptr;
    WdUpscale *p=calloc(1,sizeof(*p));
    if (!p) return nullptr;
    p->w=w; p->h=h;
    p->width=width; p->height=height;
    p->detail=detail;
#ifdef WD_VECTOR_SCALE
    p->avx2=avx2_available();
#endif
    p->luma=(Filter){coefficients(w,width),coefficients(h,height)};
    p->chroma=(Filter){coefficients(w/2,width/2),coefficients(h/2,height/2)};
    p->rows=malloc((size_t)width*TAPS*sizeof(*p->rows));
    p->lines=malloc((size_t)(width+2)*3);
    p->index=malloc((size_t)width*sizeof(*p->index));
    p->cells=malloc((size_t)(w+1)*sizeof(*p->cells));
    p->bounds=malloc((size_t)width*sizeof(*p->bounds));
    if (!p->rows || !p->lines || !p->index || !p->cells || !p->bounds ||
        !p->luma.horizontal || !p->luma.vertical ||
        !p->chroma.horizontal || !p->chroma.vertical) {
        wd_upscale_free(p);
        return nullptr;
    }
    for (int x=0;x<width;x++) {
        const uint16_t *at=p->luma.horizontal[x].at;
        p->index[x]=at[2]==at[3] && at[2] ? (uint16_t)w : at[3];
    }
    return p;
}

static inline uint8_t clamp(int value)
{
    return (uint8_t)(value<0 ? 0 : value>255 ? 255 : value);
}

KERNEL void horizontal(const Kernel *filters,const uint8_t *src,int16_t *row,int width,int channels)
{
    for (int x=0;x<width;x+=channels,filters++) {
        int a=0,b=0;
        for (int j=0;j<TAPS;j++) {
            int at=filters->at[j]*channels;
            a+=filters->coefficient[j]*src[at];
            if (channels==2) b+=filters->coefficient[j]*src[at+1];
        }
        row[x]=(int16_t)((a+128)>>8);
        if (channels==2) row[x+1]=(int16_t)((b+128)>>8);
    }
}

static inline int16_t convolve(const int16_t *k,const uint8_t *s,int c)
{
    int v=k[0]*s[0]+k[1]*s[c]+k[2]*s[2*c]+k[3]*s[3*c]+k[4]*s[4*c]+k[5]*s[5*c];
    return (int16_t)((v+128)>>8);
}

// At 2x every source pixel contributes the same two phases. Away from the
// six boundary samples both windows are contiguous, one pixel apart.
KERNEL void double_row(const Kernel *f,const uint8_t *restrict src,int16_t *restrict row,
                       int width,int channels)
{
    int n=width/channels;
    horizontal(f,src,row,6*channels,channels);
    const int16_t *a=f[6].coefficient,*b=f[7].coefficient;
    if (channels==1) {
        for (int i=0;i<n/2-6;i++) {
            row[6+i*2]=convolve(a,src+i,1);
            row[7+i*2]=convolve(b,src+i+1,1);
        }
    } else for (int i=0;i<n/2-6;i++) {
        row[12+i*4]=convolve(a,src+i*2,2);
        row[13+i*4]=convolve(a,src+i*2+1,2);
        row[14+i*4]=convolve(b,src+i*2+2,2);
        row[15+i*4]=convolve(b,src+i*2+3,2);
    }
    horizontal(f+n-6,src,row+width-6*channels,6*channels,channels);
}

// 720p to 1080p and 360p to 1080p have three repeating phases per channel.
// Leave the first and last three groups to the clamped boundary kernel.
KERNEL void triple_phase(const Kernel *f,const uint8_t *restrict src,int16_t *restrict row,
                         int width,int step,int channels)
{
    int n=width/channels;
    // Keep interleaved U and V paired through all three phases.
    horizontal(f,src,row,9*channels,channels);
    const int16_t *a=f[9].coefficient,*b=f[10].coefficient,*c=f[11].coefficient;
    if (channels==2) {
        for (int i=0;i<n/3-6;i++) {
            const uint8_t *s=src+2*(step==1 ? i : 2*i+3);
            int16_t *dst=row+18+i*6;
            dst[0]=convolve(a,s,2);
            dst[1]=convolve(a,s+1,2);
            dst[2]=convolve(b,s+2,2);
            dst[3]=convolve(b,s+3,2);
            dst[4]=convolve(c,s+2*step,2);
            dst[5]=convolve(c,s+2*step+1,2);
        }
    } else if (step==1) {
        for (int i=0;i<width/3-6;i++) {
            row[9+i*3]=convolve(a,src+i,1);
            row[10+i*3]=convolve(b,src+i+1,1);
            row[11+i*3]=convolve(c,src+i+1,1);
        }
    } else for (int i=0;i<width/3-6;i++) {
        row[9+i*3]=convolve(a,src+2*i+3,1);
        row[10+i*3]=convolve(b,src+2*i+4,1);
        row[11+i*3]=convolve(c,src+2*i+5,1);
    }
    horizontal(f+n-9,src,row+width-9*channels,9*channels,channels);
}

KERNEL void vertical(const int16_t *const rows[TAPS],const int16_t k[TAPS],
                     uint8_t *restrict dst,int width)
{
    for (int x=0;x<width;x++) {
        int v=k[0]*rows[0][x]+k[1]*rows[1][x]+k[2]*rows[2][x]+
              k[3]*rows[3][x]+k[4]*rows[4][x]+k[5]*rows[5][x];
        dst[x]=clamp((v+32768)>>16);
    }
}

static inline int least(int a,int b) { return a<b ? a : b; }
static inline int most(int a,int b) { return a>b ? a : b; }

// A source cell can cover many output samples. Derive its anti-ringing
// limits only once, then reuse the expanded row until the cell changes.
static inline Bounds limits(int a,int b,int c,int d)
{
    int low=least(least(a,b),least(c,d)),high=most(most(a,b),most(c,d));
    int margin=1+(high-low)/24;
    return (Bounds){clamp(low-margin),clamp(high+margin)};
}

KERNEL void expand(Bounds *restrict cells,Bounds *restrict bounds,const uint16_t *index,
                   const uint8_t *a,const uint8_t *b,int source,int width)
{
    // With double width, the first and last cells own one sample
    // each. Every interior cell contributes the same limits twice.
    if (width==source*2) {
        bounds[0]=limits(a[0],a[0],b[0],b[0]);
        for (int x=1;x<source;x++) {
            Bounds pair=limits(a[x-1],a[x],b[x-1],b[x]);
            bounds[x*2-1]=bounds[x*2]=pair;
        }
        bounds[width-1]=limits(a[source-1],a[source-1],b[source-1],b[source-1]);
        return;
    }
    cells[0]=limits(a[0],a[0],b[0],b[0]);
    for (int x=1;x<source;x++) cells[x]=limits(a[x-1],a[x],b[x-1],b[x]);
    cells[source]=limits(a[source-1],a[source-1],b[source-1],b[source-1]);
    for (int x=0;x<width;x++) bounds[x]=cells[index[x]];
}

KERNEL void enhance(const Bounds *bounds,const uint8_t *row,const uint8_t *above,const uint8_t *below,
                    int w,int strength,uint8_t *restrict dst)
{
    if (!strength) {
        for (int x=0;x<w;x++)
            dst[x]=(uint8_t)least(bounds[x].high,most(bounds[x].low,row[x]));
        return;
    }
    for (int x=0;x<w;x++) {
        int value=row[x];
        int laplace=4*value-above[x]-below[x]-row[x-1]-row[x+1];
        int detail=least(12,most(0,abs(laplace)-5)*strength/8);
        value+=laplace<0 ? -detail : detail;
        dst[x]=(uint8_t)least(bounds[x].high,most(bounds[x].low,value));
    }
}

static uint8_t *line(const WdUpscale *p,int y)
{
    return p->lines+1+(y%3)*(p->width+2);
}

KERNEL void finish(const WdUpscale *p,int y,const uint8_t *in,size_t stride,uint8_t *dst)
{
    const uint16_t *at=p->luma.vertical[y].at;
    if (!y || at[2]!=p->luma.vertical[y-1].at[2] || at[3]!=p->luma.vertical[y-1].at[3])
        expand(p->cells,p->bounds,p->index,in+at[2]*stride,in+at[3]*stride,p->w,p->width);
    uint8_t *row=line(p,y);
    row[-1]=row[0];
    row[p->width]=row[p->width-1];
    enhance(p->bounds,row,y ? line(p,y-1) : row,y+1<p->height ? line(p,y+1) : row,
            p->width,(int)p->detail,dst);
}

KERNEL void plane(WdUpscale *p,const uint8_t *in,size_t stride,uint8_t *out,bool chroma)
{
    int width=p->width,height=chroma ? p->height/2 : p->height;
    const Filter *f=chroma ? &p->chroma : &p->luma;
    int cache[TAPS]={-1,-1,-1,-1,-1,-1};
    for (int y=0;y<height;y++) {
        const Kernel *k=&f->vertical[y];
        const int16_t *rows[TAPS];
        for (int j=0;j<TAPS;j++) {
            int source=k->at[j],slot=source%TAPS;
            int16_t *row=p->rows+slot*width;
            if (cache[slot]!=source) {
                if (width==p->w*2 && width>=32)
                    double_row(f->horizontal,in+source*stride,row,width,chroma ? 2 : 1);
                else if (width>=36 && (width==p->w*3 || width*2==p->w*3))
                    triple_phase(f->horizontal,in+source*stride,row,width,width==p->w*3 ? 1 : 2,chroma ? 2 : 1);
                else horizontal(f->horizontal,in+source*stride,row,width,chroma ? 2 : 1);
                cache[slot]=source;
            }
            rows[j]=row;
        }
        vertical(rows,k->coefficient,chroma ? out+y*width : line(p,y),width);
        if (!chroma && y) finish(p,y-1,in,stride,out+(y-1)*width);
    }
    if (!chroma) finish(p,height-1,in,stride,out+(height-1)*width);
}

static void filter_frame(WdUpscale *p,const uint8_t *y,const uint8_t *uv,size_t stride,uint8_t *out)
{
    plane(p,y,stride,out,false);
    plane(p,uv,stride,out+p->width*p->height,true);
}

#ifdef WD_VECTOR_SCALE
[[gnu::target("avx2")]] static void filter_avx2(WdUpscale *p,const uint8_t *y,const uint8_t *uv,
                                               size_t stride,uint8_t *out)
{
    plane(p,y,stride,out,false);
    plane(p,uv,stride,out+p->width*p->height,true);
}
#endif

bool wd_upscale_nv12(WdUpscale *p,const uint8_t *y,const uint8_t *uv,size_t stride,
                     uint8_t *packed,size_t capacity)
{
    if (!p || !y || !uv || !packed || stride<(unsigned)p->w || stride>SIZE_MAX/(unsigned)p->h ||
        capacity<(size_t)p->width*p->height*3/2) return false;
#ifdef WD_VECTOR_SCALE
    if (p->avx2) filter_avx2(p,y,uv,stride,packed);
    else
#endif
    filter_frame(p,y,uv,stride,packed);
    return true;
}

bool wd_rotate_nv12(const uint8_t *y,const uint8_t *uv,size_t stride,int w,int h,
                    unsigned degrees,uint8_t *packed,size_t capacity)
{
    if (!valid(w,h) || !y || !uv || !packed || stride<(unsigned)w || stride>SIZE_MAX/(unsigned)h ||
        degrees>270 || degrees%90 || capacity<(size_t)w*h*3/2) return false;
    for (int c=1;c<=2;c++) {
        const uint8_t *in=c==1 ? y : uv;
        uint8_t *out=packed+(c==1 ? 0 : w*h);
        int nx=w/c,ny=h/c;
        for (int j=0;j<ny;j++) for (int i=0;i<nx;i++) {
            int dest=degrees==90 ? i*ny+ny-1-j :
                degrees==180 ? (ny-1-j)*nx+nx-1-i :
                degrees==270 ? (nx-1-i)*ny+j : j*nx+i;
            out[dest*c]=in[j*stride+i*c];
            if (c==2) out[dest*2+1]=in[j*stride+i*2+1];
        }
    }
    return true;
}
