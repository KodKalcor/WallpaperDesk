#include "release.h"
#include "shared.h"
#include <errno.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

#if __has_include(<curl/curl.h>) && __has_include(<openssl/evp.h>) && !defined(WD_NO_UPDATES)
#define CURL_DISABLE_TYPECHECK
#include <curl/curl.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#define HTTP(F) F(curl_global_init) F(curl_easy_init) F(curl_easy_cleanup) \
    F(curl_easy_perform) F(curl_easy_setopt) F(curl_easy_getinfo)
#define SSL(F) F(d2i_PUBKEY) F(EVP_PKEY_free) F(EVP_MD_CTX_new) F(EVP_MD_CTX_free) \
    F(EVP_DigestVerifyInit) F(EVP_DigestVerify) F(EVP_sha256) F(EVP_DigestInit_ex) \
    F(EVP_DigestUpdate) F(EVP_DigestFinal_ex)
#define MEMBER(name) typeof(&name) name;
static struct { HTTP(MEMBER) SSL(MEMBER) bool ready; } api;
#undef MEMBER

static void initialize(void)
{
    void *lib=wd_shared("libcrypto.so.3");
    if (!lib) lib=wd_shared("libcrypto.so.1.1");
    if (!lib) return;
#define LOAD(name) do { \
    void *symbol=dlsym(lib,#name); \
    static_assert(sizeof(api.name)==sizeof(symbol)); \
    if (!symbol) return; \
    memcpy(&api.name,&symbol,sizeof(symbol)); \
} while (0);
    SSL(LOAD)
    lib=wd_shared("libcurl.so.4");
    if (!lib) return;
    HTTP(LOAD)
#undef LOAD
    api.ready=api.curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK;
}

bool wd_net_open(void)
{
    static pthread_once_t once=PTHREAD_ONCE_INIT;
    return pthread_once(&once,initialize)==0 && api.ready;
}

bool wd_net_signature(const unsigned char *data,size_t size,const unsigned char signature[WD_SIGNATURE_BYTES])
{
    unsigned char der[WD_PUBLIC_BYTES];
    if (!wd_net_open() || !wd_update_key(der)) return false;
    const unsigned char *p=der;
    EVP_PKEY *key=api.d2i_PUBKEY(nullptr,&p,sizeof(der));
    EVP_MD_CTX *ctx=api.EVP_MD_CTX_new();
    bool ok=key && p==der+sizeof(der) && ctx &&
        api.EVP_DigestVerifyInit(ctx,nullptr,api.EVP_sha256(),nullptr,key)==1 &&
        api.EVP_DigestVerify(ctx,signature,WD_SIGNATURE_BYTES,data,size)==1;
    api.EVP_MD_CTX_free(ctx);
    api.EVP_PKEY_free(key);
    return ok;
}

bool wd_net_digest(int fd,const atomic_bool *cancel,unsigned char result[WD_DIGEST_BYTES])
{
    if (!wd_net_open()) return false;
    EVP_MD_CTX *ctx=api.EVP_MD_CTX_new();
    if (!ctx) return false;
    bool ok=api.EVP_DigestInit_ex(ctx,api.EVP_sha256(),nullptr)==1;
    unsigned char bytes[32768];
    while (ok && !atomic_load(cancel)) {
        ssize_t n=read(fd,bytes,sizeof(bytes));
        if (n<0 && errno==EINTR) continue;
        if (!n) break;
        ok=n>0 && api.EVP_DigestUpdate(ctx,bytes,(size_t)n)==1;
    }
    unsigned count=0;
    ok=ok && !atomic_load(cancel) && api.EVP_DigestFinal_ex(ctx,result,&count)==1 && count==WD_DIGEST_BYTES;
    api.EVP_MD_CTX_free(ctx);
    return ok;
}

typedef struct {
    CURL *session;
    size_t left;
    const atomic_bool *cancel;
    WdBytes receive;
    void *context;
} Transfer;

static size_t incoming(char *data,size_t unit,size_t count,void *context)
{
    Transfer *t=context;
    if (!unit || count>t->left/unit || atomic_load(t->cancel)) return 0;
    size_t n=unit*count;
    t->left-=n;
    long status=0;
    if (api.curl_easy_getinfo(t->session,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK) return 0;
    if (status==200 && !t->receive(t->context,data,n)) return 0;
    return n;
}

static int progress(void *context,curl_off_t total,curl_off_t now,curl_off_t send,curl_off_t sent)
{
    (void)total; (void)now; (void)send; (void)sent;
    const Transfer *t=context;
    return atomic_load(t->cancel) ? 1 : 0;
}

int wd_net_fetch(const char *url,char location[WD_LOCATION_LIMIT],unsigned limit,
                 const atomic_bool *cancel,WdBytes receive,void *context)
{
    if (!wd_net_open()) return 0;
    CURL *session=api.curl_easy_init();
    if (!session) return 0;
    Transfer transfer={session,limit,cancel,receive,context};
    long status=0;
#define SET(option,value) if (api.curl_easy_setopt(session,CURLOPT_##option,value)!=CURLE_OK) goto done
    SET(URL,url);
    SET(USERAGENT,"WallpaperDesk/" WD_VERSION);
    SET(NOSIGNAL,1L);
    SET(SSLVERSION,(long)CURL_SSLVERSION_TLSv1_2);
    SET(SSL_VERIFYPEER,1L);
    SET(SSL_VERIFYHOST,2L);
    SET(FOLLOWLOCATION,0L);
    SET(CONNECTTIMEOUT,10L);
    SET(TIMEOUT,limit<=WD_MANIFEST_LIMIT ? 20L : 240L);
    SET(LOW_SPEED_LIMIT,100L);
    SET(LOW_SPEED_TIME,20L);
    SET(MAXFILESIZE_LARGE,(curl_off_t)limit);
    SET(WRITEFUNCTION,incoming);
    SET(WRITEDATA,&transfer);
    SET(XFERINFOFUNCTION,progress);
    SET(XFERINFODATA,&transfer);
    SET(NOPROGRESS,0L);
#undef SET
    if (api.curl_easy_perform(session)!=CURLE_OK ||
        api.curl_easy_getinfo(session,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK) status=0;
    if (status>=300 && status<400) {
        char *next=nullptr;
        if (api.curl_easy_getinfo(session,CURLINFO_REDIRECT_URL,&next)==CURLE_OK &&
            next && strlen(next)<WD_LOCATION_LIMIT) memcpy(location,next,strlen(next)+1);
    }
done:
    api.curl_easy_cleanup(session);
    return (int)status;
}
#else
bool wd_net_open(void) { return false; }
bool wd_net_signature(const unsigned char *data,size_t size,const unsigned char signature[WD_SIGNATURE_BYTES])
{ (void)data; (void)size; (void)signature; return false; }
bool wd_net_digest(int fd,const atomic_bool *cancel,unsigned char result[WD_DIGEST_BYTES])
{ (void)fd; (void)cancel; (void)result; return false; }
int wd_net_fetch(const char *url,char location[WD_LOCATION_LIMIT],unsigned limit,
                 const atomic_bool *cancel,WdBytes receive,void *context)
{ (void)url; (void)location; (void)limit; (void)cancel; (void)receive; (void)context; return 0; }
#endif
