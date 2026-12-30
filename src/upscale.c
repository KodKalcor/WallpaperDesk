#include "upscale.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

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

struct WdUpscale {
    Filter luma,chroma;
    int16_t *rows;
    uint8_t *lines;
    int w,h,width,height;
    WdDetail detail;
};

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
    p->luma=(Filter){coefficients(w,width),coefficients(h,height)};
    p->chroma=(Filter){coefficients(w/2,width/2),coefficients(h/2,height/2)};
    p->rows=malloc((size_t)width*TAPS*sizeof(*p->rows));
    p->lines=malloc((size_t)width*3);
    if (!p->rows || !p->lines || !p->luma.horizontal || !p->luma.vertical ||
        !p->chroma.horizontal || !p->chroma.vertical) {
        wd_upscale_free(p);
        return nullptr;
    }
    return p;
}

static inline uint8_t clamp(int value)
{
    return (uint8_t)(value<0 ? 0 : value>255 ? 255 : value);
}

static void horizontal(const Kernel *filters,const uint8_t *src,int16_t *row,int width,int channels)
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

static void vertical(const int16_t *const rows[TAPS],const int16_t k[TAPS],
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

// Limit ringing against the source cell. Restrict detail enhancement to
// luma, suppress small changes in flat areas and cap strong-edge gain.
static void finish(const WdUpscale *p,int y,const uint8_t *in,size_t stride,uint8_t *dst)
{
    int w=p->width;
    const uint8_t *row=p->lines+(y%3)*w;
    const uint8_t *above=y ? p->lines+((y+2)%3)*w : row;
    const uint8_t *below=y+1<p->height ? p->lines+((y+1)%3)*w : row;
    const uint8_t *a=in+p->luma.vertical[y].at[2]*stride;
    const uint8_t *b=in+p->luma.vertical[y].at[3]*stride;
    int strength=(int)p->detail;
    for (int x=0;x<w;x++) {
        int i=p->luma.horizontal[x].at[2],j=p->luma.horizontal[x].at[3];
        int low=least(least(a[i],a[j]),least(b[i],b[j]));
        int high=most(most(a[i],a[j]),most(b[i],b[j]));
        int margin=1+(high-low)/24;
        int value=row[x];
        int laplace=4*value-above[x]-below[x]-row[x ? x-1 : 0]-row[x+1<w ? x+1 : x];
        int detail=least(12,most(0,abs(laplace)-5)*strength/8);
        value+=laplace<0 ? -detail : detail;
        dst[x]=clamp(least(high+margin,most(low-margin,value)));
    }
}

static void plane(WdUpscale *p,const uint8_t *in,size_t stride,uint8_t *out,bool chroma)
{
    int width=p->width,height=chroma ? p->height/2 : p->height;
    const Filter *f=chroma ? &p->chroma : &p->luma;
    int cache[TAPS]={-1,-1,-1,-1,-1,-1};
    for (int y=0;y<height;y++) {
        const Kernel *k=&f->vertical[y];
        const int16_t *rows[TAPS];
        for (int j=0;j<TAPS;j++) {
            int line=k->at[j],slot=line%TAPS;
            int16_t *row=p->rows+slot*width;
            if (cache[slot]!=line) {
                horizontal(f->horizontal,in+line*stride,row,width,chroma ? 2 : 1);
                cache[slot]=line;
            }
            rows[j]=row;
        }
        vertical(rows,k->coefficient,chroma ? out+y*width : p->lines+(y%3)*width,width);
        if (!chroma && y) finish(p,y-1,in,stride,out+(y-1)*width);
    }
    if (!chroma) finish(p,height-1,in,stride,out+(height-1)*width);
}

bool wd_upscale_nv12(WdUpscale *p,const uint8_t *y,const uint8_t *uv,size_t stride,
                     uint8_t *packed,size_t capacity)
{
    if (!p || !y || !uv || !packed || stride<(unsigned)p->w || stride>SIZE_MAX/(unsigned)p->h ||
        capacity<(size_t)p->width*p->height*3/2) return false;
    plane(p,y,stride,packed,false);
    plane(p,uv,stride,packed+p->width*p->height,true);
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
