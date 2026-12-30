#include "win_update.h"
#include <bcrypt.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The embedded key is a fixed DER SubjectPublicKeyInfo with a 3072-bit
// modulus and exponent 65537. Only the public part ships with the player.
bool wd_verify_catalog(const unsigned char *data,size_t size,const unsigned char *signature)
{
    static const unsigned char exponent[]={1,0,1};
    unsigned char der[WD_PUBLIC_BYTES],digest[WD_DIGEST_BYTES];
    if (!data || !signature || !size || size>WD_MANIFEST_LIMIT || !wd_update_key(der) ||
        memcmp(der+sizeof(der)-sizeof(exponent),exponent,sizeof(exponent))) return false;
    struct {
        BCRYPT_RSAKEY_BLOB header;
        unsigned char bytes[sizeof(exponent)+WD_SIGNATURE_BYTES];
    } blob={.header={BCRYPT_RSAPUBLIC_MAGIC,3072,sizeof(exponent),WD_SIGNATURE_BYTES,0,0}};
    memcpy(blob.bytes,exponent,sizeof(exponent));
    memcpy(blob.bytes+sizeof(exponent),der+sizeof(der)-WD_SIGNATURE_BYTES-5,WD_SIGNATURE_BYTES);
    BCRYPT_ALG_HANDLE sha=nullptr,rsa=nullptr;
    BCRYPT_KEY_HANDLE key=nullptr;
    BCRYPT_PKCS1_PADDING_INFO padding={BCRYPT_SHA256_ALGORITHM};
    bool ok=BCryptOpenAlgorithmProvider(&sha,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0 &&
        BCryptHash(sha,nullptr,0,(PUCHAR)data,(ULONG)size,digest,sizeof(digest))==0 &&
        BCryptOpenAlgorithmProvider(&rsa,BCRYPT_RSA_ALGORITHM,nullptr,0)==0 &&
        BCryptImportKeyPair(rsa,nullptr,BCRYPT_RSAPUBLIC_BLOB,&key,(PUCHAR)&blob,
                            sizeof(blob.header)+sizeof(blob.bytes),0)==0 &&
        BCryptVerifySignature(key,&padding,digest,sizeof(digest),(PUCHAR)signature,
                              WD_SIGNATURE_BYTES,BCRYPT_PAD_PKCS1)==0;
    if (key) BCryptDestroyKey(key);
    if (rsa) BCryptCloseAlgorithmProvider(rsa,0);
    if (sha) BCryptCloseAlgorithmProvider(sha,0);
    return ok;
}

bool wd_verify_file(HANDLE file,const WdPackage *package)
{
    LARGE_INTEGER size;
    if (!package || !package->size || package->size>WD_PACKAGE_MAX ||
        !GetFileSizeEx(file,&size) || size.QuadPart!=package->size ||
        !SetFilePointerEx(file,(LARGE_INTEGER){},nullptr,FILE_BEGIN)) return false;
    unsigned char buffer[32768],digest[WD_DIGEST_BYTES];
    BCRYPT_ALG_HANDLE sha=nullptr;
    BCRYPT_HASH_HANDLE hash=nullptr;
    bool ok=BCryptOpenAlgorithmProvider(&sha,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0 &&
            BCryptCreateHash(sha,&hash,nullptr,0,nullptr,0,0)==0;
    unsigned left=package->size;
    while (ok && left) {
        DWORD n=0;
        ok=ReadFile(file,buffer,left<sizeof(buffer) ? left : sizeof(buffer),&n,nullptr) && n && n<=left &&
            BCryptHashData(hash,buffer,n,0)==0;
        if (ok) left-=n;
    }
    ok=ok && BCryptFinishHash(hash,digest,sizeof(digest),0)==0 &&
       !memcmp(digest,package->sha256,sizeof(digest));
    if (hash) BCryptDestroyHash(hash);
    if (sha) BCryptCloseAlgorithmProvider(sha,0);
    return ok;
}

static const WCHAR repository[]=L"https://github.com/KodKalcor/WallpaperDesk/releases/";
static const WCHAR assets[]=L"https://release-assets.githubusercontent.com/github-production-release-asset/1516835790/";

bool wd_trusted_url(const WCHAR *url)
{
    if (!url || (wcsncmp(url,repository,WD_LEN(repository)-1) &&
                 wcsncmp(url,assets,WD_LEN(assets)-1))) return false;
    // Keep signed release-object query strings byte-for-byte unchanged.
    for (const WCHAR *p=url;*p;p++) if (*p<=32 || *p>=127 || *p==L'\\' || *p==L'#') return false;
    return !wcsstr(url,L"/../") && !wcsstr(url,L"/./");
}

static HINTERNET request(HINTERNET session,const WCHAR *initial,HINTERNET *connection)
{
    WCHAR url[8192];
    if (!wd_copy(url,WD_LEN(url),initial)) return nullptr;
    for (int hop=0;hop<4 && wd_trusted_url(url);hop++) {
        bool direct=!wcsncmp(url,repository,WD_LEN(repository)-1);
        const WCHAR *host=direct ? L"github.com" : L"release-assets.githubusercontent.com";
        const WCHAR *path=wcschr(url+8,L'/');
        if (!path) break;
        HINTERNET server=WinHttpConnect(session,host,INTERNET_DEFAULT_HTTPS_PORT,0);
        if (!server) break;
        HINTERNET req=WinHttpOpenRequest(server,L"GET",path,nullptr,WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH|WINHTTP_FLAG_ESCAPE_DISABLE);
        DWORD status=0,n=sizeof(status);
        DWORD skip=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_COOKIES;
        bool sent=req && WinHttpSetOption(req,WINHTTP_OPTION_DISABLE_FEATURE,&skip,sizeof(skip)) &&
            WinHttpSendRequest(req,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0) &&
            WinHttpReceiveResponse(req,nullptr) &&
            WinHttpQueryHeaders(req,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX,&status,&n,WINHTTP_NO_HEADER_INDEX);
        if (sent && status==200) {
            *connection=server;
            return req;
        }
        n=sizeof(url);
        bool follow=sent && (status==301 || status==302 || status==303 || status==307 || status==308) &&
            WinHttpQueryHeaders(req,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,url,&n,
                                WINHTTP_NO_HEADER_INDEX) && n<sizeof(url);
        if (req) WinHttpCloseHandle(req);
        WinHttpCloseHandle(server);
        if (!follow) break;
    }
    return nullptr;
}

// Catalog and package share the transport. No authorization header, cookies,
// persistent identifier, personal filename or monitor metadata is sent.
WdUpgradeState wd_fetch_update(const WCHAR *url,unsigned char *data,DWORD *length,HANDLE file)
{
    if (!wd_trusted_url(url) || !length || !*length ||
        *length>(data ? WD_MANIFEST_LIMIT : WD_PACKAGE_MAX)) return WD_UP_UNTRUSTED;
    HINTERNET session=WinHttpOpen(WD_ID,WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
    if (!session) return WD_UP_NETWORK;
    WinHttpSetTimeouts(session,6000,8000,10000,15000);
    HINTERNET connection=nullptr;
    HINTERNET req=request(session,url,&connection);
    WdUpgradeState result=WD_UP_NETWORK;
    if (req) {
        DWORD total=0;
        uint64_t until=GetTickCount64()+(data ? 45000 : 600000);
        unsigned char chunk[32768];
        while (GetTickCount64()<until) {
            DWORD n=0;
            if (!WinHttpReadData(req,chunk,sizeof(chunk),&n)) break;
            if (!n) {
                if (!total || (!data && total!=*length)) result=WD_UP_UNTRUSTED;
                else { *length=total; result=WD_UP_READY; }
                break;
            }
            if (n>*length-total) { result=WD_UP_UNTRUSTED; break; }
            if (data) memcpy(data+total,chunk,n);
            else {
                DWORD wrote=0;
                if (!WriteFile(file,chunk,n,&wrote,nullptr) || wrote!=n) { result=WD_UP_DISK; break; }
            }
            total+=n;
        }
        WinHttpCloseHandle(req);
    }
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return result;
}

bool wd_portable(const WCHAR *program)
{
    WCHAR dir[WD_PATH],path[WD_PATH];
    DWORD size=sizeof(dir);
    return RegGetValueW(HKEY_CURRENT_USER,L"Software\\KodKalcor\\WallpaperDesk",L"InstallDir",
                        RRF_RT_REG_SZ,nullptr,dir,&size)!=ERROR_SUCCESS ||
           !wd_join(path,WD_PATH,dir,WD_ID L".exe") || _wcsicmp(program,path)!=0;
}

bool wd_upgrade_path(WCHAR *path,uint64_t token,const WCHAR *leaf)
{
    WCHAR dir[64];
    if (!token || swprintf(dir,WD_LEN(dir),L"update-%016llx",(unsigned long long)token)<0 ||
        !wd_data(path,dir)) return false;
    return !leaf || wd_join(path,WD_PATH,path,leaf);
}

static WdUpdateResult catalog(WdUpgrade *job,WdPackage *package)
{
    const char *suffix=job->view.portable ? "windows-" WD_ARCH ".zip" : "windows-" WD_ARCH ".msi";
    return wd_update_parse(job->catalog,job->length,suffix,WD_VERSION,wd_verify_catalog,package);
}

bool wd_upgrade_catalog(WdUpgrade *job,WdPackage *package)
{
    return catalog(job,package)==WD_UPDATE_AVAILABLE && job->view.size==package->size &&
        !memcmp(job->view.version,package->version,sizeof(package->version));
}

static WdUpgradeState download(WdUpgrade *job)
{
    WdPackage package;
    if (!wd_upgrade_catalog(job,&package)) return WD_UP_UNTRUSTED;
    char link[320];
    WCHAR url[320],file[WD_PATH];
    if (!wd_package_url(&package,link,sizeof(link)) ||
        !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,link,-1,url,WD_LEN(url))) return WD_UP_UNTRUSTED;
    if (!wd_upgrade_path(file,job->token,nullptr) || !CreateDirectoryW(file,nullptr) ||
        !wd_upgrade_path(file,job->token,job->view.portable ? L"package.zip" : L"package.msi")) return WD_UP_DISK;
    HANDLE output=CreateFileW(file,GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if (output==INVALID_HANDLE_VALUE) return WD_UP_DISK;
    DWORD length=package.size;
    WdUpgradeState result=wd_fetch_update(url,nullptr,&length,output);
    if (result==WD_UP_READY && !FlushFileBuffers(output)) result=WD_UP_DISK;
    if (result==WD_UP_READY && !wd_verify_file(output,&package)) result=WD_UP_UNTRUSTED;
    CloseHandle(output);
    if (result!=WD_UP_READY) DeleteFileW(file);
    return result;
}

WdUpgradeState wd_receive(WdUpgrade *job)
{
    if (job->view.state==WD_UP_LOADING) return download(job);
    if (job->view.state!=WD_UP_CHECKING) return WD_UP_FAILED;
    job->length=WD_MANIFEST_LIMIT;
    WdUpgradeState result=wd_fetch_update(WD_WIDEN(WD_MANIFEST_URL),job->catalog,&job->length,INVALID_HANDLE_VALUE);
    if (result!=WD_UP_READY) return result;
    WdPackage package;
    WdUpdateResult checked=catalog(job,&package);
    if (checked==WD_UPDATE_MISSING) return WD_UP_MISSING;
    if (checked!=WD_UPDATE_AVAILABLE && checked!=WD_UPDATE_CURRENT) return WD_UP_UNTRUSTED;
    memcpy(job->view.version,package.version,sizeof(job->view.version));
    job->view.size=package.size;
    return checked==WD_UPDATE_AVAILABLE ? WD_UP_OFFER : WD_UP_CURRENT;
}
