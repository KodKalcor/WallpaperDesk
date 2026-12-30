#include "compare.h"

typedef struct { int a,b,mix; } Point;
typedef struct { Point luma,chroma; } Axis;
typedef struct { int y,rv,gu,gv,bu; } Matrix;

// Convert output pixel centers to clamped source coordinates, in Q8.
// For the processed image the luma coordinate is exactly the output pixel.
static Point point(int pixel,int source,int target)
{
    int pos=(int)(((int64_t)(2*pixel+1)*source*128+target/2)/target)-128;
    if (pos<=0) return (Point){0,0,0};
    if (pos>=(source-1)*256) return (Point){source-1,source-1,0};
    return (Point){pos/256,pos/256+1,pos%256};
}

static Axis axis(int pixel,int source,int target)
{
    return (Axis){point(pixel,source,target),point(pixel,source/2,target)};
}

static int sample(const uint8_t *data,size_t stride,int step,Point x,Point y)
{
    const uint8_t *a=data+stride*y.a,*b=data+stride*y.b;
    int p=a[step*x.a]*(256-x.mix)+a[step*x.b]*x.mix;
    int q=b[step*x.a]*(256-x.mix)+b[step*x.b]*x.mix;
    return (p*(256-y.mix)+q*y.mix+32768)/65536;
}

static uint32_t channel(int value)
{
    return value<=0 ? 0u : value>=255*256 ? 255u : (uint32_t)(value+128)/256;
}

static void convert(const WdPixels *frame,int w,int h,int width,int height,Matrix m,
                    int black,uint32_t *out)
{
    Axis cols[WD_PATCH_WIDTH];
    for (int x=0;x<w;x++) cols[x]=axis(x+(width-w)/2,frame->width,width);
    for (int y=0;y<h;y++) {
        Axis row=axis(y+(height-h)/2,frame->height,height);
        for (int x=0;x<w;x++) {
            Axis col=cols[x];
            int l=m.y*(sample(frame->y,frame->stride,1,col.luma,row.luma)-black);
            int u=sample(frame->uv,frame->stride,2,col.chroma,row.chroma)-128;
            int v=sample(frame->uv+1,frame->stride,2,col.chroma,row.chroma)-128;
            uint32_t r=channel(l+m.rv*v),g=channel(l-m.gu*u-m.gv*v),b=channel(l+m.bu*u);
            *out++=0xff000000u|(r<<16)|(g<<8)|b;
        }
    }
}

bool wd_compare_nv12(const WdPixels frames[2],WdMatrix matrix,bool full,WdComparison *result)
{
    static const Matrix limited[]={{298,409,100,208,516},{298,459,55,136,541},{298,430,48,167,548}};
    static const Matrix complete[]={{256,359,88,183,454},{256,403,48,120,475},{256,377,42,146,482}};
    if (!frames || !result || (unsigned)matrix>WD_BT2020) return false;
    int width=frames[1].width,height=frames[1].height;
    for (int i=0;i<2;i++) {
        const WdPixels *f=&frames[i];
        if (!f->y || !f->uv || f->width<2 || f->height<2 ||
            f->width>4096 || f->height>4096 || ((f->width|f->height)&1) ||
            f->width>width || f->height>height || f->stride<(size_t)f->width ||
            f->stride>SIZE_MAX/(size_t)f->height) return false;
    }
    int w=width<WD_PATCH_WIDTH ? width : WD_PATCH_WIDTH;
    int h=height<WD_PATCH_HEIGHT ? height : WD_PATCH_HEIGHT;
    Matrix m=full ? complete[matrix] : limited[matrix];
    for (int i=0;i<2;i++)
        convert(&frames[i],w,h,width,height,m,full ? 0 : 16,result->pixels[i]);
    result->width=w;
    result->height=h;
    return true;
}
