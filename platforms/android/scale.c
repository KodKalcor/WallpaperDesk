#include "upscale.h"
#include <jni.h>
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

JNIEXPORT jlong JNICALL ENTRY(scaleOpen)(JNIEnv *env,jclass self,jint w,jint h,
                                        jint target,jint detail,jintArray dimensions)
{
    (void)self;
    int x,y;
    if (!dimensions || (*env)->GetArrayLength(env,dimensions)!=2 ||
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
    (*env)->SetIntArrayRegion(env,dimensions,0,2,(jint[]){x,y});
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

JNIEXPORT void JNICALL ENTRY(scaleClose)(JNIEnv *env,jclass self,jlong handle)
{
    (void)env;
    (void)self;
    clear((Scale *)(intptr_t)handle);
}
