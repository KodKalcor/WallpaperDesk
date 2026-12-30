#include "native.h"
#include "release.h"
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>
#if __has_include(<CommonCrypto/CommonDigest.h>)
#include <CommonCrypto/CommonDigest.h>
typedef CC_SHA256_CTX Digest;
#else
// The standalone C cross compiler ships Darwin libc, but no framework SDK.
// CommonCrypto owns the contents of the context (108 bytes in the system SDK).
typedef struct { alignas(16) unsigned char storage[256]; } Digest;
#endif

typedef struct {
    Obj (*make_key)(Obj,Obj,Obj *);
    bool (*verify)(Obj,Obj,Obj,Obj,Obj *);
    int (*begin)(Digest *);
    int (*update)(Digest *,const void *,uint32_t);
    int (*end)(unsigned char *,Digest *);
    Obj key_type,rsa,key_class,public_class,algorithm,delegate;
    bool available;
} Services;

static Services api;

// NSURLSession serializes a session's delegate calls. The lock additionally
// protects removal on timeout or cancellation, so no late callback can ever
// touch the worker's stack, a closed descriptor or a subsequent request.
typedef struct Transfer {
    Obj delegate;
    dispatch_semaphore_t finished;
    char *location;
    WdBytes receive;
    void *context;
    const atomic_bool *cancel;
    unsigned left;
    int status;
    bool failed;
    struct Transfer *next;
} Transfer;

static Transfer *transfers;
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;

static Transfer *find(Obj delegate)
{
    for (Transfer *p=transfers;p;p=p->next) if (p->delegate==delegate) return p;
    return nullptr;
}

// The system supplies this completion block. Invoke it synchronously with
// a null request to prevent automatic redirects. The shared client validates
// each destination before a fresh session can be created.
typedef struct RedirectReply {
    void *isa;
    int32_t flags,reserved;
    void (*invoke)(struct RedirectReply *,Obj);
} RedirectReply;

static void redirect(Obj self,Sel selector,Obj session,Obj task,Obj response,Obj request,RedirectReply *reply)
{
    (void)selector; (void)session; (void)task;
    pthread_mutex_lock(&gate);
    Transfer *t=find(self);
    if (t) {
        const char *url=A0(const char *,GET(GET(request,"URL"),"absoluteString"),"UTF8String");
        size_t n=url ? strnlen(url,WD_LOCATION_LIMIT) : 0;
        if (n && n<WD_LOCATION_LIMIT) {
            memcpy(t->location,url,n+1);
            t->status=(int)A0(long,response,"statusCode");
        } else t->failed=true;
    }
    pthread_mutex_unlock(&gate);
    reply->invoke(reply,nullptr);
}

static void received(Obj self,Sel selector,Obj session,Obj task,Obj data)
{
    (void)selector; (void)session;
    pthread_mutex_lock(&gate);
    Transfer *t=find(self);
    bool stop=!t;
    if (t && !t->failed) {
        size_t size=A0(size_t,data,"length");
        int status=(int)A0(long,GET(task,"response"),"statusCode");
        if (size>t->left || atomic_load(t->cancel)) t->failed=true;
        else {
            t->left-=(unsigned)size;
            if (size && status==200 && !t->status) {
                const void *bytes=A0(const void *,data,"bytes");
                if (!bytes || !t->receive(t->context,bytes,size)) t->failed=true;
            }
        }
        stop=t->failed;
    }
    pthread_mutex_unlock(&gate);
    if (stop) ACTION(task,"cancel");
}

static void completed(Obj self,Sel selector,Obj session,Obj task,Obj error)
{
    (void)selector; (void)session;
    pthread_mutex_lock(&gate);
    Transfer *t=find(self);
    if (t) {
        if (error || t->failed) t->status=0;
        else if (!t->status) t->status=(int)A0(long,GET(task,"response"),"statusCode");
        dispatch_semaphore_signal(t->finished);
    }
    pthread_mutex_unlock(&gate);
}

static void load(void)
{
    if (!dlopen("/System/Library/Frameworks/Security.framework/Security",RTLD_NOW|RTLD_GLOBAL)) return;
#define SYMBOL(field,name) do { \
    void *fn=dlsym(RTLD_DEFAULT,#name); \
    static_assert(sizeof(api.field)==sizeof(fn)); \
    if (!fn) return; \
    memcpy(&api.field,&fn,sizeof(fn)); \
} while (0)
    SYMBOL(make_key,SecKeyCreateWithData);
    SYMBOL(verify,SecKeyVerifySignature);
    SYMBOL(begin,CC_SHA256_Init);
    SYMBOL(update,CC_SHA256_Update);
    SYMBOL(end,CC_SHA256_Final);
#undef SYMBOL
    api.key_type=wd_constant("kSecAttrKeyType");
    api.rsa=wd_constant("kSecAttrKeyTypeRSA");
    api.key_class=wd_constant("kSecAttrKeyClass");
    api.public_class=wd_constant("kSecAttrKeyClassPublic");
    api.algorithm=wd_constant("kSecKeyAlgorithmRSASignatureMessagePKCS1v15SHA256");
    if (!api.key_type || !api.rsa || !api.key_class || !api.public_class || !api.algorithm ||
        !CLS("NSURLSession") || !CLS("NSURLSessionConfiguration")) return;
    Obj cls=wd_make_class("NSObject","WDReleaseConnection");
    if (!cls || !wd_adopt(cls,"NSURLSessionDataDelegate") ||
        !wd_method(cls,"URLSession:task:willPerformHTTPRedirection:newRequest:completionHandler:",
                   (Method)redirect,"v@:@@@@@?") ||
        !wd_method(cls,"URLSession:dataTask:didReceiveData:",(Method)received,"v@:@@@") ||
        !wd_method(cls,"URLSession:task:didCompleteWithError:",(Method)completed,"v@:@@@")) return;
    oc.register_class(cls);
    api.delegate=cls;
    api.available=true;
}

bool wd_net_open(void)
{
    static pthread_once_t once=PTHREAD_ONCE_INIT;
    return !pthread_once(&once,load) && api.available;
}

static Obj bytes(const unsigned char *data,size_t size)
{
    return A2(Obj,CLS("NSData"),"dataWithBytes:length:",const void *,data,size_t,size);
}

bool wd_net_signature(const unsigned char *data,size_t size,const unsigned char signature[WD_SIGNATURE_BYTES])
{
    // SecKey accepts an RSA public key in PKCS #1 format. This is the content
    // of the fixed SPKI BIT STRING shared by all clients.
    static const unsigned char prefix[]={
        0x30,0x82,0x01,0xa2,0x30,0x0d,0x06,0x09,0x2a,0x86,0x48,0x86,
        0xf7,0x0d,0x01,0x01,0x01,0x05,0x00,0x03,0x82,0x01,0x8f,0x00
    };
    unsigned char der[WD_PUBLIC_BYTES];
    if (!wd_update_key(der) || memcmp(der,prefix,sizeof(prefix))) return false;
    Obj params=GET(CLS("NSMutableDictionary"),"dictionary");
    A2(void,params,"setObject:forKey:",Obj,api.rsa,Obj,api.key_type);
    A2(void,params,"setObject:forKey:",Obj,api.public_class,Obj,api.key_class);
    Obj encoded=bytes(der+sizeof(prefix),sizeof(der)-sizeof(prefix));
    Obj key=encoded && params ? api.make_key(encoded,params,nullptr) : nullptr;
    if (!key) return false;
    Obj message=bytes(data,size),sig=bytes(signature,WD_SIGNATURE_BYTES);
    bool ok=message && sig && api.verify(key,api.algorithm,message,sig,nullptr);
    oc.release_cf(key);
    return ok;
}

bool wd_net_digest(int fd,const atomic_bool *cancel,unsigned char result[WD_DIGEST_BYTES])
{
    Digest hash={};
    unsigned char chunk[65536];
    if (!api.begin(&hash) || lseek(fd,0,SEEK_SET)!=0) return false;
    while (!atomic_load(cancel)) {
        ssize_t size=read(fd,chunk,sizeof(chunk));
        if (size<0 && errno==EINTR) continue;
        if (size==0) return api.end(result,&hash)==1;
        if (size<0 || !api.update(&hash,chunk,(uint32_t)size)) return false;
    }
    return false;
}

int wd_net_fetch(const char *url,char location[WD_LOCATION_LIMIT],unsigned limit,
                 const atomic_bool *cancel,WdBytes receive,void *context)
{
    if (atomic_load(cancel) || strncmp(url,"https://",8)) return 0;
    Obj pool=NEW("NSAutoreleasePool");
    Obj config=GET(CLS("NSURLSessionConfiguration"),"ephemeralSessionConfiguration");
    PUT(config,"setURLCredentialStorage:",nullptr);
    PUT(config,"setHTTPCookieStorage:",nullptr);
    PUT(config,"setURLCache:",nullptr);
    FLAG(config,"setHTTPShouldSetCookies:",false);
    FLAG(config,"setWaitsForConnectivity:",false);
    unsigned timeout=limit<=WD_MANIFEST_LIMIT ? 20 : 240;
    A1(void,config,"setTimeoutIntervalForRequest:",double,15.0);
    A1(void,config,"setTimeoutIntervalForResource:",double,(double)timeout);
    Obj target=A1(Obj,CLS("NSURL"),"URLWithString:",Obj,wd_string(url));
    Obj request=target ? A1(Obj,CLS("NSMutableURLRequest"),"requestWithURL:",Obj,target) : nullptr;
    A2(void,request,"setValue:forHTTPHeaderField:",Obj,wd_string("WallpaperDesk/" WD_VERSION),Obj,wd_string("User-Agent"));
    A2(void,request,"setValue:forHTTPHeaderField:",Obj,wd_string("identity"),Obj,wd_string("Accept-Encoding"));
    Transfer t={.delegate=GET(api.delegate,"new"),.finished=dispatch_semaphore_create(0),
                .location=location,.receive=receive,.context=context,.cancel=cancel,.left=limit};
    Obj session=request && config && t.delegate && t.finished ?
        A3(Obj,CLS("NSURLSession"),"sessionWithConfiguration:delegate:delegateQueue:",
           Obj,config,Obj,t.delegate,Obj,nullptr) : nullptr;
    Obj task=A1(Obj,session,"dataTaskWithRequest:",Obj,request);
    if (task) {
        pthread_mutex_lock(&gate);
        t.next=transfers;
        transfers=&t;
        pthread_mutex_unlock(&gate);
        ACTION(task,"resume");
        bool done=false;
        for (unsigned i=0;i<timeout*10+10 && !atomic_load(cancel);i++) {
            if (!dispatch_semaphore_wait(t.finished,dispatch_time(DISPATCH_TIME_NOW,100*NSEC_PER_MSEC))) {
                done=true;
                break;
            }
        }
        pthread_mutex_lock(&gate);
        Transfer **slot=&transfers;
        while (*slot!=&t) slot=&(*slot)->next;
        *slot=t.next;
        if (!done || atomic_load(cancel)) t.status=0;
        pthread_mutex_unlock(&gate);
    }
    ACTION(session,"invalidateAndCancel");
    if (t.finished) dispatch_release(t.finished);
    wd_drop(t.delegate);
    wd_drop(pool);
    return t.status;
}
