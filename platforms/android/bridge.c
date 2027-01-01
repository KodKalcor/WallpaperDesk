#include "plan.h"
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ENTRY(name) Java_io_github_kodkalcor_wallpaperdesk_Native_##name
typedef struct {
    WdDeck deck;
    WdTransition transition;
    WdResume resume;
    uint64_t media[WD_STEPS];
} Session;
#define DECK ((WdDeck *)(intptr_t)handle)
#define MIX (&((Session *)(intptr_t)handle)->transition)
#define UNUSED (void)env; (void)type

JNIEXPORT jlong JNICALL ENTRY(allocate)(JNIEnv *env,jclass type)
{
    UNUSED;
    WdDeck *deck=calloc(1,sizeof(Session));
    if (deck) wd_deck_reset(deck);
    return (jlong)(intptr_t)deck;
}

JNIEXPORT void JNICALL ENTRY(dispose)(JNIEnv *env,jclass type,jlong handle)
{
    UNUSED;
    free(DECK);
}

JNIEXPORT jboolean JNICALL ENTRY(add)(JNIEnv *env,jclass type,jlong handle,jint seconds,jint minute,jint fit)
{
    UNUSED;
    return DECK && wd_deck_add(DECK,(unsigned)seconds,(unsigned)minute,(WdFit)fit);
}

JNIEXPORT jint JNICALL ENTRY(start)(JNIEnv *env,jclass type,jlong handle,jint mode,
                                   jint seed,jint index,jint local)
{
    UNUSED;
    return DECK ? wd_deck_start(DECK,mode,(uint32_t)seed,index,(unsigned)local) : WD_NO_MEDIA;
}

JNIEXPORT void JNICALL ENTRY(appearance)(JNIEnv *env,jclass type,jlong handle,jboolean dark)
{
    UNUSED;
    if (DECK) DECK->dark=dark!=0;
}

JNIEXPORT void JNICALL ENTRY(ready)(JNIEnv *env,jclass type,jlong handle,jboolean video,
                                    jlong duration,jlong now,jint local)
{
    UNUSED;
    if (DECK) wd_deck_ready(DECK,video,duration>0 ? (uint64_t)duration : 0,(uint64_t)now,(unsigned)local);
}

JNIEXPORT jint JNICALL ENTRY(tick)(JNIEnv *env,jclass type,jlong handle,jlong now,jint local,
                                   jboolean active,jint fade)
{
    UNUSED;
    if (active && DECK) ((Session *)(intptr_t)handle)->resume=(WdResume){};
    return DECK ? wd_transition_tick(MIX,DECK,(uint64_t)now,(unsigned)local,active,(unsigned)fade) : WD_NO_MEDIA;
}

JNIEXPORT jint JNICALL ENTRY(delay)(JNIEnv *env,jclass type,jlong handle,jlong now,jint fade)
{
    UNUSED;
    return DECK ? wd_transition_delay(MIX,DECK,(uint64_t)now,(unsigned)fade) : WD_STAY;
}

JNIEXPORT jint JNICALL ENTRY(move)(JNIEnv *env,jclass type,jlong handle,jint direction,jlong now,jint fade)
{
    UNUSED;
    return DECK ? wd_transition_move(MIX,DECK,(uint64_t)now,direction,(unsigned)fade) : WD_NO_MEDIA;
}

JNIEXPORT jint JNICALL ENTRY(skip)(JNIEnv *env,jclass type,jlong handle,jlong now)
{
    UNUSED;
    if (!DECK) return WD_NO_MEDIA;
    return MIX->active ? wd_transition_skip(MIX,DECK,(uint64_t)now) : wd_deck_skip(DECK);
}

JNIEXPORT void JNICALL ENTRY(stage)(JNIEnv *env,jclass type,jlong handle,jboolean video,
                                    jlong duration,jlong now,jboolean still)
{
    UNUSED;
    if (DECK) wd_transition_ready(MIX,DECK,(uint64_t)now,video,duration>0 ? (uint64_t)duration : 0,still);
}

JNIEXPORT jint JNICALL ENTRY(weight)(JNIEnv *env,jclass type,jlong handle,jlong now)
{
    UNUSED;
    return DECK ? wd_transition_weight(MIX,(uint64_t)now) : WD_STAY;
}

JNIEXPORT void JNICALL ENTRY(commit)(JNIEnv *env,jclass type,jlong handle,jlong now,jint local)
{
    UNUSED;
    if (DECK) wd_transition_commit(MIX,DECK,(uint64_t)now,(unsigned)local);
}

JNIEXPORT void JNICALL ENTRY(cancel)(JNIEnv *env,jclass type,jlong handle)
{
    UNUSED;
    if (DECK) wd_transition_cancel(MIX,DECK);
}

JNIEXPORT void JNICALL ENTRY(length)(JNIEnv *env,jclass type,jlong handle,jint item,jint duration)
{
    UNUSED;
    Session *s=(Session *)(intptr_t)handle;
    if (s && (unsigned)item<s->deck.count && duration>0) s->media[item]=(unsigned)duration;
}

JNIEXPORT void JNICALL ENTRY(hidden)(JNIEnv *env,jclass type,jlong handle,jlong now,jboolean count)
{
    UNUSED;
    Session *s=(Session *)(intptr_t)handle;
    if (s) wd_resume_hold(&s->resume,(uint64_t)now,count);
}

JNIEXPORT jintArray JNICALL ENTRY(follow)(JNIEnv *env,jclass type,jlong handle,
                                           jlong now,jint local,jint fade,jboolean hold)
{
    (void)type;
    Session *s=(Session *)(intptr_t)handle;
    if (!s) return nullptr;
    WdMoment m;
    if (!wd_resume_step(&s->resume,MIX,DECK,s->media,(uint64_t)now,
                        (unsigned)fade,(unsigned)local,&m)) return nullptr;
    if (hold) s->resume=(WdResume){};
    int amount=m.incoming>=0 ? (int)wd_blend_weight(&MIX->blend,(uint64_t)now) : WD_STAY;
    jint values[]={wd_current(&m.at),(jint)m.position_ms,m.incoming,(jint)wd_incoming_position(&m,s->media),amount,
                   (jint)s->resume.pass};
    jintArray result=(*env)->NewIntArray(env,6);
    if (result) (*env)->SetIntArrayRegion(env,result,0,6,values);
    return result;
}

static bool line(JNIEnv *env,jobjectArray result,unsigned i,const char *prefix,const char *path)
{
    size_t base=strlen(prefix),len=strlen(path);
    jbyteArray bytes=(*env)->NewByteArray(env,(jsize)(base+len));
    if (!bytes) return false;
    (*env)->SetByteArrayRegion(env,bytes,0,(jsize)base,(const jbyte *)prefix);
    if (len) (*env)->SetByteArrayRegion(env,bytes,(jsize)base,(jsize)len,(const jbyte *)path);
    (*env)->SetObjectArrayElement(env,result,(jsize)i,bytes);
    (*env)->DeleteLocalRef(env,bytes);
    return !(*env)->ExceptionCheck(env);
}

// Java uses UTF-16. Return validated UTF-8 bytes to preserve supplementary
// characters in filenames without going through JNI's modified UTF-8.
JNIEXPORT jobjectArray JNICALL ENTRY(parse)(JNIEnv *env,jclass type,jbyteArray source)
{
    (void)type;
    if (!source) return nullptr;
    jsize size=(*env)->GetArrayLength(env,source);
    if (size<=0 || size>WD_PLAN_LIMIT) return nullptr;
    char *data=malloc((size_t)size+1);
    if (!data) return nullptr;
    (*env)->GetByteArrayRegion(env,source,0,size,(jbyte *)data);
    data[size]=0;
    WdPlan plan={};
    bool valid=!(*env)->ExceptionCheck(env) && !memchr(data,0,(size_t)size) && wd_plan_parse(&plan,data);
    free(data);
    if (!valid) return nullptr;
    jclass array=(*env)->FindClass(env,"[B");
    jobjectArray result=array ? (*env)->NewObjectArray(env,(jsize)plan.deck.count+1,array,nullptr) : nullptr;
    char prefix[64];
    snprintf(prefix,sizeof(prefix),"%d",wd_plan_preset(&plan));
    if (result && !line(env,result,0,prefix,"")) result=nullptr;
    for (unsigned i=0;result && i<plan.deck.count;i++) {
        const WdStep *step=&plan.deck.steps[i];
        snprintf(prefix,sizeof(prefix),"%u\t%u\t%d\t",step->seconds,step->minute,step->fit);
        if (!line(env,result,i+1,prefix,plan.paths[i])) result=nullptr;
    }
    wd_plan_release(&plan);
    return result;
}
