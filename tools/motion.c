// Offline drawing tool for the three silent example loops. No file or network input.
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include <fcntl.h>
#include <io.h>
#include <wchar.h>

enum { W=1280,H=720,FRAMES=240 };
typedef struct { float r,g,b; } Light;
static const float tau=6.28318530718f;
static Light screen[H][W];
static uint8_t rgb[H][W][3];

static float limit(float a) { return fminf(1.f,fmaxf(0.f,a)); }
static Light mix(Light a,Light b,float s)
{
    s=limit(s);
    return (Light){a.r+(b.r-a.r)*s,a.g+(b.g-a.g)*s,a.b+(b.b-a.b)*s};
}
static Light glow(Light a,Light b,float s)
{
    return (Light){a.r+b.r*s,a.g+b.g*s,a.b+b.b*s};
}
static float random_value(uint32_t x)
{
    x=(x^(x>>16))*0x7feb352du;
    x=(x^(x>>15))*0x846ca68bu;
    return (float)((x^(x>>16))&65535u)/65535.f;
}
static float noise(float x)
{
    float f=floorf(x);
    uint32_t i=(uint32_t)(int)f;
    float t=x-f;
    t=t*t*(3-2*t);
    return random_value(i)*(1-t)+random_value(i+1)*t;
}
static void spot(int x,int y,float scale,Light color,int radius)
{
    for (int j=-radius;j<=radius;j++) for (int i=-radius;i<=radius;i++) {
        if (x+i<0 || x+i>=W || y+j<0 || y+j>=H) continue;
        float falloff=1.f/(1.f+(i*i+j*j)*4.f);
        Light *p=&screen[y+j][x+i];
        *p=glow(*p,color,scale*falloff);
    }
}
static void stars(float t,int count,int reach)
{
    for (int j=0;j<count;j++) {
        int x=(int)(random_value(j*13u)*W), y=(int)(random_value(j*431u)*reach);
        float k=random_value(j*61u);
        spot(x,y,k*k*(.53f+.3f*sinf(t*2+j)),(Light){.78f,.9f,1},k>.95f ? 3 : 1);
    }
}
static void north(float t)
{
    const int shore=H*72/100;
    for (int x=0;x<W;x++) {
        float u=(float)x/W;
        for (int y=0;y<shore;y++) {
            float v=(float)y/shore;
            screen[y][x]=mix((Light){.014f,.018f,.106f},(Light){.095f,.27f,.46f},v*v);
        }
        for (int n=0;n<3;n++) {
            float a=u*6.2f+n*1.7f+.24f*sinf(t+n*1.6f);
            float edge=.26f+.31f*u+.096f*sinf(a*1.87f)+.048f*sinf(a*4.32f)+.064f*n;
            edge+=.014f*noise(107+u*50+2*sinf(t+n));
            float ray=(.52f+.28f*noise(32+u*155+6*cosf(t))+.2f*noise(133+u*380+3*sinf(t)));
            float power=(.24f+.9f*powf(.5f+.5f*cosf(a*2.7f+n),2))*ray;
            Light bottom=n==1 ? (Light){.12f,.47f,.49f} : (Light){.04f,.8f,.55f};
            for (int y=0;y<shore;y++) {
                float d=edge-(float)y/shore;
                if (d<-.11f) continue;
                float z=d<0 ? d*41.f : d*6.3f;
                Light hue=mix(bottom,(Light){.39f,.075f,.69f},.12f+d*3.3f+n*.04f);
                screen[y][x]=glow(screen[y][x],hue,power/(1+z*z));
            }
        }
        for (int n=0;n<3;n++) {
            float peaks=.61f+.075f*n+.21f*sinf(u*3.3f+.5f*n)+.09f*noise(x*.017f+17*n);
            peaks+=.026f*noise(x*.11f+221*n)+.008f*noise(x*.51f);
            Light rock=mix((Light){.077f,.15f,.28f},(Light){.008f,.016f,.054f},n*.5f);
            int top=(int)(peaks*shore);
            for (int y=top;y<shore;y++) screen[y][x]=mix(rock,(Light){.085f,.2f,.34f},.15f*(y-top)/80);
        }
    }
    stars(t,1750,280);
    for (int y=shore;y<H;y++) {
        float v=(float)(y-shore)/(H-shore);
        float roll=1.5f*sinf(y*.14f+t)+cosf(y*.33f-t);
        for (int x=0;x<W;x++) {
            float wave=(noise((float)y*5.13f+x*.014f+roll)-.5f)*v;
            int sy=shore-1-(int)((y-shore)*2.1f+wave*74);
            if (sy<0) sy=0;
            if (sy>=shore) sy=shore-1;
            screen[y][x]=mix((Light){.009f,.019f,.072f},screen[sy][x],.61f+wave*.34f);
        }
    }
}

static void silk(float t)
{
    for (int x=0;x<W;x++) {
        float u=(float)x/W,dx=u-.6f;
        for (int y=0;y<H;y++) {
            float dy=(float)y/H-.5f;
            screen[y][x]=mix((Light){.024f,.013f,.097f},(Light){.16f,.027f,.39f},1.f/(1+27*(dx*dx+dy*dy)));
        }
        for (int n=0;n<4;n++) {
            float a=3.1f*u+.77f*n+.37f*cosf(t+n);
            float bend=.5f+.16f*sinf(2*a+.43f*sinf(t))+.12f*sinf(a*3.1f+n*.56f);
            float span=.128f*sinf(a*2.63f+n*.9f+.39f*cosf(t-n));
            float amplitude=.62f+.34f*sinf(6*u-t+n*4);
            Light line=mix((Light){.15f,.52f,1},(Light){1,.14f,.5f},.46f+.47f*cosf(5*u+n*3+t));
            for (int y=0;y<H;y++) {
                float d=((float)y/H-bend)*9;
                Light *p=&screen[y][x];
                *p=glow(*p,line,amplitude*.072f/(1+d*d));
            }
            for (int j=0;j<86;j++) {
                float v=j/85.f;
                float h=bend+v*span+.039f*sinf(4*v+3*a+.32f*sinf(t));
                float fy=h*H;
                int iy=(int)fy;
                float shimmer=.32f+.68f*powf(.5f+.5f*cosf(5*u-t+v*3+n),3);
                float scale=(.26f+.73f*v*v)*amplitude*shimmer;
                for (int k=-3;k<=3;k++) {
                    if (iy+k<0 || iy+k>=H) continue;
                    float d=fy-iy-k;
                    Light *p=&screen[iy+k][x];
                    *p=glow(*p,line,scale*(.065f+.21f/(1+3*d*d)));
                }
            }
        }
    }
    stars(t,490,H);
}

static void dunes(float t)
{
    float cx=.61f+.018f*sinf(t),cy=.326f+.016f*cosf(t);
    for (int x=0;x<W;x++) {
        float u=(float)x/W;
        for (int y=0;y<H;y++) {
            float v=(float)y/H,dx=(u-cx)*W/H,dy=v-cy,d=dx*dx+dy*dy;
            Light sky=mix((Light){.68f,.19f,.32f},(Light){1.f,.72f,.42f},v*2.12f);
            sky=glow(sky,(Light){.42f,.26f,.09f},1.f/(1+31*d));
            screen[y][x]=mix(sky,(Light){1,.964f,.785f},(.0196f-d)*2400);
        }
        for (int n=0;n<8;n++) {
            float s=n/7.f;
            float a=4.4f*u-1.42f*n+.27f*sinf(t+n*.74f);
            float top=.427f+.49f*s+(.04f+.083f*s)*cosf(a)+.044f*sinf(a*1.86f+.12f*cosf(t+n));
            float light=.5f+.48f*sinf(a+1.6f*sinf(a));
            Light dark=mix((Light){.91f,.35f,.2f},(Light){.12f,.026f,.135f},s);
            Light ridge=mix((Light){1,.69f,.32f},(Light){.82f,.12f,.18f},s);
            int first=(int)(top*H);
            for (int y=first;y<H;y++) {
                float down=(float)(y-first)/H;
                Light tint=mix(dark,ridge,(.3f+light)/(1+down*(14+27*s)));
                tint=glow(tint,(Light){.2f,.13f,.051f},.91f/(1+down*680));
                screen[y][x]=mix(tint,(Light){.34f,.035f,.19f},down*1.6f);
            }
        }
    }
    for (int j=0;j<84;j++) {
        int x=(int)(W*random_value(11*j)+41*sinf(t+.6f*j)),y=(int)(H*(.4f+.62f*random_value(3*j))+15*cosf(t+j));
        spot(x,y,.19f+.15f*sinf(j+t),(Light){1,.72f,.37f},2);
    }
}

int wmain(int argc,wchar_t **argv)
{
    if (argc!=2 || _isatty(_fileno(stdout))) return 2;
    _setmode(_fileno(stdout),_O_BINARY);
    void (*draw)(float)=!wcscmp(argv[1],L"north") ? north :
                        !wcscmp(argv[1],L"silk") ? silk : dunes;
    for (int i=0;i<FRAMES;i++) {
        draw(tau*i/FRAMES);
        for (int y=0;y<H;y++) for (int x=0;x<W;x++) {
            Light c=screen[y][x];
            float grain=(random_value((unsigned)(x+y*W))-.5f)*1.8f+.5f;
            rgb[y][x][0]=(uint8_t)fminf(255,fmaxf(0,255*limit(c.r)+grain));
            rgb[y][x][1]=(uint8_t)fminf(255,fmaxf(0,255*limit(c.g)+grain));
            rgb[y][x][2]=(uint8_t)fminf(255,fmaxf(0,255*limit(c.b)+grain));
        }
        if (fwrite(rgb,sizeof(rgb),1,stdout)!=1) return 1;
    }
    return 0;
}
