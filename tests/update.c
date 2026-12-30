#include "update.h"
#include <stdio.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr,"update:%d %s\n",__LINE__,#test); return 1; } } while (0)
#define HASH "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
#define META "WallpaperDesk updates 1\nversion 0.12.1\n"
#define ROW "file windows-x64.msi 257 " HASH "\n"

// Isolate the grammar tests from the OS signature API. The platform tests
// separately verify actual signatures over unmodified and damaged releases.
static bool fixture(const unsigned char *data,size_t size,const unsigned char sig[WD_SIGNATURE_BYTES])
{
    return data && size>0 && data[size-1]=='\n' && sig[0]==0xab && sig[WD_SIGNATURE_BYTES-1]==0xab;
}

static WdUpdateResult parse(const char *text,const char *suffix,const char *installed,WdPackage *out)
{
    char bytes[WD_MANIFEST_LIMIT+1];
    size_t n=strlen(text);
    memcpy(bytes,text,n);
    memcpy(bytes+n,"signature ",10);
    n+=10;
    for (unsigned i=0;i<WD_SIGNATURE_BYTES;i++,n+=2) memcpy(bytes+n,"ab",2);
    bytes[n++]='\n';
    return wd_update_parse((const unsigned char *)bytes,n,suffix,installed,fixture,out);
}

#ifdef _WIN32
int wmain(void)
#else
int main(void)
#endif
{
    const char target[]="windows-x64.msi";
    WdPackage package;
    uint32_t v;
    unsigned char key[WD_PUBLIC_BYTES];
    CHECK(wd_update_key(key) && key[0]==0x30 && key[WD_PUBLIC_BYTES-1]==1);
    CHECK(wd_version_number("0.0.0",&v) && !v);
    CHECK(wd_version_number("255.255.65535",&v) && v==UINT32_MAX);
    const char *invalid[]={"","0","0.1","1.2.3.4","0.5.0-rc","1.00.1","255.1.65536","1.256.0",
                           "256.0.0","9.8.-1","-1.0.0","0.0.0 ","429496729600.1.1","a.0.1"};
    for (unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++) CHECK(!wd_version_number(invalid[i],&v));
    CHECK(parse(META "file android.apk 1 " HASH "\n" ROW,target,"0.9.9",&package)==WD_UPDATE_AVAILABLE);
    CHECK(package.size==257 && !strcmp(package.version,"0.12.1") && package.sha256[31]==255);
    char url[256];
    CHECK(!wd_package_url(&package,url,10) && wd_package_url(&package,url,sizeof(url)));
    CHECK(!strcmp(url,WD_RELEASES_URL "download/v0.12.1/WallpaperDesk-0.12.1-windows-x64.msi"));
    package.name[20]='/';
    CHECK(!wd_package_url(&package,url,sizeof(url)));
    CHECK(parse(META ROW,target,"0.12.1",&package)==WD_UPDATE_CURRENT);
    CHECK(parse(META ROW,target,"0.13.0",&package)==WD_UPDATE_CURRENT);
    CHECK(parse(META ROW,"linux-x64.deb","0.4.0",&package)==WD_UPDATE_MISSING && !package.size);
    const char *bad[]={
        META, META ROW ROW, META ROW "file android.apk 3 " HASH "\n", META ROW "\n",
        META "file ../bad 3 " HASH "\n", META "file x..zip 2 " HASH "\n",
        META "file x:a 0 " HASH "\n", META "file now.exe 0 " HASH "\n",
        META "file now.exe 020 " HASH "\n", META "file now.exe 536870913 " HASH "\n",
        META "file now.exe 333333333333333333333 " HASH "\n",
        META "file sample 3 999\n", META "file sample 1 " HASH "f\n",
        META "file sample 1 " HASH, META "file bad.zip 1 " HASH "\r\n",
        "WallpaperDesk updates 2\nversion 0.2.1\n" ROW
    };
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)
        CHECK(parse(bad[i],target,"0.1.0",&package)==WD_UPDATE_INVALID && !package.size);
    unsigned char junk[WD_MANIFEST_LIMIT+1]={};
    CHECK(wd_update_parse(junk,sizeof(junk),target,"0.1.0",fixture,&package)==WD_UPDATE_INVALID);
    memcpy(junk,META ROW "signature ",sizeof(META ROW "signature ")-1);
    size_t n=sizeof(META ROW "signature ")-1;
    memset(junk+n,'0',2*WD_SIGNATURE_BYTES);
    n+=2*WD_SIGNATURE_BYTES;
    junk[n++]='\n';
    CHECK(wd_update_parse(junk,n,target,"0.1.0",fixture,&package)==WD_UPDATE_UNTRUSTED);
    CHECK(wd_update_parse(junk,n,target,"0.1.0",nullptr,&package)==WD_UPDATE_INVALID);
    puts("Version, limits, canonical update records, target selection and URL checks OK");
    return 0;
}
