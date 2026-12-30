#include "update.h"
#include <jni.h>
#include <stdio.h>
#include <string.h>

// The Android signature provider is called synchronously on the same worker
// thread as the common parser. No reference survives the JNI entry point.
static thread_local JNIEnv *environment;
static thread_local jclass bridge;

static jbyteArray array(JNIEnv *env,const unsigned char *data,size_t length)
{
    jbyteArray bytes=(*env)->NewByteArray(env,(jsize)length);
    if (bytes) (*env)->SetByteArrayRegion(env,bytes,0,(jsize)length,(const jbyte *)data);
    return bytes;
}

static bool verify(const unsigned char *data,size_t length,const unsigned char *signature)
{
    JNIEnv *env=environment;
    unsigned char key[WD_PUBLIC_BYTES];
    if (!env || !bridge || !wd_update_key(key)) return false;
    jmethodID method=(*env)->GetStaticMethodID(env,bridge,"verifySignature","([B[B[B)Z");
    if (!method) return false;
    jbyteArray der=array(env,key,sizeof(key));
    if (!der) return false;
    jbyteArray body=array(env,data,length);
    if (!body) return false;
    jbyteArray signed_bytes=array(env,signature,WD_SIGNATURE_BYTES);
    if (!signed_bytes) return false;
    jboolean ok=(*env)->CallStaticBooleanMethod(env,bridge,method,der,body,signed_bytes);
    return !(*env)->ExceptionCheck(env) && ok;
}

JNIEXPORT jobjectArray JNICALL Java_io_github_kodkalcor_wallpaperdesk_Native_catalog(
        JNIEnv *env,jclass type,jbyteArray input,jstring installed)
{
    if (!input || !installed) return nullptr;
    jsize n=(*env)->GetArrayLength(env,input);
    if (n<1 || n>WD_MANIFEST_LIMIT) return nullptr;
    unsigned char bytes[WD_MANIFEST_LIMIT];
    (*env)->GetByteArrayRegion(env,input,0,n,(jbyte *)bytes);
    if ((*env)->ExceptionCheck(env)) return nullptr;
    const char *version=(*env)->GetStringUTFChars(env,installed,nullptr);
    if (!version) return nullptr;
    WdPackage package;
    environment=env;
    bridge=type;
    WdUpdateResult result=wd_update_parse(bytes,(size_t)n,"android.apk",version,verify,&package);
    bridge=nullptr;
    environment=nullptr;
    (*env)->ReleaseStringUTFChars(env,installed,version);
    if ((*env)->ExceptionCheck(env) || result<WD_UPDATE_CURRENT) return nullptr;
    jclass string=(*env)->FindClass(env,"java/lang/String");
    if (!string) return nullptr;
    if (result==WD_UPDATE_CURRENT) return (*env)->NewObjectArray(env,0,string,nullptr);

    char url[256],size[20],digest[WD_DIGEST_BYTES*2+1];
    if (!wd_package_url(&package,url,sizeof(url))) return nullptr;
    snprintf(size,sizeof(size),"%u",package.size);
    for (size_t i=0;i<WD_DIGEST_BYTES;i++) snprintf(digest+2*i,3,"%02x",package.sha256[i]);
    const char *fields[]={package.version,size,url,digest};
    jobjectArray output=(*env)->NewObjectArray(env,4,string,nullptr);
    if (!output) return nullptr;
    for (int i=0;i<4;i++) {
        jstring value=(*env)->NewStringUTF(env,fields[i]);
        if (!value) return nullptr;
        (*env)->SetObjectArrayElement(env,output,i,value);
        if ((*env)->ExceptionCheck(env)) return nullptr;
    }
    return output;
}
