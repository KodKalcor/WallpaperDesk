#include "upscale.h"
#include "compare.h"
#include <jni.h>
#include <android/bitmap.h>
#include <stdlib.h>

#define ENTRY(name) Java_io_github_kodkalcor_wallpaperdesk_Native_##name

typedef struct {
    WdUpscale *filter;
    int width[2],height[2];
    size_t size[2];
    uint8_t *frame[2];
    bool filled;
} Scale;

static void clear(Scale *s)
{
    if (!s) return;
    wd_upscale_free(s->filter);
    free(s->frame[0]);
    free(s->frame[1]);
    free(s);
}

JNIEXPORT jintArray JNICALL ENTRY(scaleSizes)(JNIEnv *env,jclass self,jint w,jint h)
{
    (void)self;
    jint sizes[WD_SCALE_COUNT*2]={};
    for (int i=0;i<WD_SCALE_COUNT;i++) {
        int x,y;
        if (wd_scale_dimensions(w,h,(WdScaleTarget)i,&x,&y)) {
            sizes[2*i]=x;
            sizes[2*i+1]=y;
        }
    }
    jintArray result=(*env)->NewIntArray(env,WD_SCALE_COUNT*2);
    if (result) (*env)->SetIntArrayRegion(env,result,0,WD_SCALE_COUNT*2,sizes);
    return result;
}

JNIEXPORT jintArray JNICALL ENTRY(scaleChoice)(JNIEnv *env,jclass self,jint w,jint h,
                                               jint width,jint height,jint fit,jint mask)
{
    (void)self;
    WdRect screen={0,0,width,height};
    WdScaleChoice choice=wd_scale_choice(w,h,&screen,1,(WdFit)fit,(unsigned)mask);
    jint values[]={choice.target==WD_SCALE_COUNT ? -1 : (jint)choice.target,
                   choice.original_fits,choice.copy_fits};
    jintArray result=(*env)->NewIntArray(env,3);
    if (result) (*env)->SetIntArrayRegion(env,result,0,3,values);
    return result;
}

JNIEXPORT jlong JNICALL ENTRY(scaleOpen)(JNIEnv *env,jclass self,jint w,jint h,
                                        jint target,jint detail,jintArray dimensions)
{
    (void)self;
    int x,y;
    jsize n=dimensions ? (*env)->GetArrayLength(env,dimensions) : 0;
    if ((n!=2 && n!=4) ||
        !wd_scale_dimensions(w,h,(WdScaleTarget)target,&x,&y)) return 0;
    Scale *s=calloc(1,sizeof(*s));
    if (!s) return 0;
    s->filter=wd_upscale_new(w,h,x,y,(WdDetail)detail);
    for (int i=0;i<2;i++) {
        s->width[i]=i ? x : w;
        s->height[i]=i ? y : h;
        s->size[i]=(size_t)s->width[i]*s->height[i]*3/2;
        s->frame[i]=malloc(s->size[i]);
    }
    if (!s->filter || !s->frame[0] || !s->frame[1]) { clear(s); return 0; }
    jint size[]={x,y,x<WD_PATCH_WIDTH ? x : WD_PATCH_WIDTH,y<WD_PATCH_HEIGHT ? y : WD_PATCH_HEIGHT};
    (*env)->SetIntArrayRegion(env,dimensions,0,n,size);
    if ((*env)->ExceptionCheck(env)) { clear(s); return 0; }
    return (jlong)(intptr_t)s;
}

// The Image buffers belong to the codec. They are only borrowed for this call.
// Decode and encode can block independently without pinning a Java byte array.
JNIEXPORT jboolean JNICALL ENTRY(scaleFrame)(JNIEnv *env,jclass self,jlong handle,jboolean output,
        jobject luma,jobject blue,jobject red,jintArray layout)
{
    (void)self;
    Scale *s=(Scale *)(intptr_t)handle;
    int slot=output ? 1 : 0;
    if (!s || s->filled!=(bool)output || !layout || (*env)->GetArrayLength(env,layout)!=12)
        return JNI_FALSE;
    jint meta[12];
    (*env)->GetIntArrayRegion(env,layout,0,12,meta);
    if ((*env)->ExceptionCheck(env)) return JNI_FALSE;
    jobject buffer[]={luma,blue,red};
    WdPlane planes[3];
    for (int c=0;c<3;c++) {
        if (!buffer[c]) return JNI_FALSE;
        jint *m=meta+4*c;
        jlong capacity=(*env)->GetDirectBufferCapacity(env,buffer[c]);
        uint8_t *data=(*env)->GetDirectBufferAddress(env,buffer[c]);
        if (!data || m[0]<0 || m[1]<=m[0] || m[1]>capacity || m[2]<=0 || m[3]<=0)
            return JNI_FALSE;
        planes[c]=(WdPlane){data+m[0],(size_t)(m[1]-m[0]),(size_t)m[2],(size_t)m[3]};
    }
    if (!wd_nv12_planes(planes,s->width[slot],s->height[slot],
                        s->frame[slot],s->size[slot],!output)) return JNI_FALSE;
    if (!output && !wd_upscale_nv12(s->filter,s->frame[0],s->frame[0]+s->width[0]*s->height[0],
                                    s->width[0],s->frame[1],s->size[1])) return JNI_FALSE;
    s->filled=!output;
    return JNI_TRUE;
}

static bool bitmap(JNIEnv *env,jobject dest,const uint32_t *source,int w,int h)
{
    AndroidBitmapInfo info={};
    void *base=nullptr;
    if (!dest || AndroidBitmap_getInfo(env,dest,&info)!=ANDROID_BITMAP_RESULT_SUCCESS ||
        info.format!=ANDROID_BITMAP_FORMAT_RGBA_8888 || info.width!=(unsigned)w ||
        info.height!=(unsigned)h || info.stride<info.width*4 || info.stride%4 ||
        AndroidBitmap_lockPixels(env,dest,&base)!=ANDROID_BITMAP_RESULT_SUCCESS) return false;
    if (base) for (int y=0;y<h;y++) {
        uint32_t *out=(uint32_t *)((uint8_t *)base+(size_t)y*info.stride);
        for (int x=0;x<w;x++) {
            uint32_t pixel=*source++;
            out[x]=(pixel&0xff00ff00u)|((pixel&0xffu)<<16)|((pixel>>16)&0xffu);
        }
    }
    return AndroidBitmap_unlockPixels(env,dest)==ANDROID_BITMAP_RESULT_SUCCESS && base;
}

// The same decoded input and filtered output used by an export. No bitmap
// is locked during decoding, scaling or colour conversion.
JNIEXPORT jboolean JNICALL ENTRY(scaleCompare)(JNIEnv *env,jclass self,jlong handle,
        jint matrix,jboolean full,jobject left,jobject right)
{
    (void)self;
    Scale *s=(Scale *)(intptr_t)handle;
    if (!s || !s->filled || (unsigned)matrix>WD_BT2020) return JNI_FALSE;
    WdPixels views[2];
    for (int i=0;i<2;i++) {
        int w=s->width[i],h=s->height[i];
        views[i]=(WdPixels){s->frame[i],s->frame[i]+w*h,(size_t)w,w,h};
    }
    WdComparison *pair=malloc(sizeof(*pair));
    bool ok=pair && wd_compare_nv12(views,(WdMatrix)matrix,full,pair) &&
        bitmap(env,left,pair->pixels[0],pair->width,pair->height) &&
        bitmap(env,right,pair->pixels[1],pair->width,pair->height);
    free(pair);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL ENTRY(scaleClose)(JNIEnv *env,jclass self,jlong handle)
{
    (void)env;
    (void)self;
    clear((Scale *)(intptr_t)handle);
}
