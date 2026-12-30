#include "update.h"
#include "update_public.h"
#include <stdio.h>
#include <string.h>

static int nibble(unsigned char c)
{
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    return -1;
}

static bool decode(const unsigned char *str,unsigned char *out,size_t bytes)
{
    for (size_t i=0;i<bytes;i++) {
        int a=nibble(str[2*i]),b=nibble(str[2*i+1]);
        if (a<0 || b<0) return false;
        out[i]=(unsigned char)(16*a+b);
    }
    return true;
}

bool wd_update_key(unsigned char der[WD_PUBLIC_BYTES])
{
    static const unsigned char key[]=WD_PUBLIC_KEY_HEX;
    static_assert(sizeof(key)==WD_PUBLIC_BYTES*2+1);
    return decode(key,der,WD_PUBLIC_BYTES);
}

static bool decimal(const char **at,char delimiter,unsigned maximum,unsigned *out)
{
    const char *p=*at;
    if (*p<'0' || *p>'9' || (*p=='0' && p[1]!=delimiter)) return false;
    unsigned n=0;
    do {
        unsigned digit=(unsigned)(*p++-'0');
        if (n>(maximum-digit)/10) return false;
        n=n*10+digit;
    } while (*p>='0' && *p<='9');
    if (*p!=delimiter) return false;
    *at=p+1;
    *out=n;
    return true;
}

// The same component limits as the Windows Installer ProductVersion field.
bool wd_version_number(const char *text,uint32_t *number)
{
    unsigned major,minor,revision;
    if (!text || !number || !decimal(&text,'.',255,&major) || !decimal(&text,'.',255,&minor) ||
        !decimal(&text,0,65535,&revision)) return false;
    *number=(major<<24)|(minor<<16)|revision;
    return true;
}

static bool label(const char *s,size_t n)
{
    if (n<2 || n>48 || s[0]<'a' || s[0]>'z') return false;
    for (size_t i=1;i<n;i++) {
        char c=s[i];
        if ((c>='a' && c<='z') || (c>='0' && c<='9')) continue;
        if (i==n-1 || (c!='-' && c!='_' && c!='.') || (c=='.' && s[i-1]=='.')) return false;
    }
    return true;
}

WdUpdateResult wd_update_parse(const unsigned char *bytes,size_t size,const char *suffix,
                               const char *installed,WdVerifySignature verify,WdPackage *package)
{
    static const char header[]="WallpaperDesk updates 1\nversion ";
    enum { trailer=10+2*WD_SIGNATURE_BYTES+1 };
    unsigned char signature[WD_SIGNATURE_BYTES];
    uint32_t current,latest;
    if (!package) return WD_UPDATE_INVALID;
    *package=(WdPackage){};
    if (!bytes || !suffix || !verify || size>WD_MANIFEST_LIMIT || size<sizeof(header)+trailer ||
        !wd_version_number(installed,&current) || !label(suffix,strlen(suffix))) return WD_UPDATE_INVALID;
    size_t body=size-trailer;
    if (bytes[size-1]!='\n' || bytes[body-1]!='\n' || memcmp(bytes+body,"signature ",10) ||
        !decode(bytes+body+10,signature,sizeof(signature))) return WD_UPDATE_INVALID;
    // Authenticate the original bytes before trusting any version, size or digest.
    if (!verify(bytes,body,signature)) return WD_UPDATE_UNTRUSTED;
    if (memcmp(bytes,header,sizeof(header)-1)) return WD_UPDATE_INVALID;
    for (size_t i=0;i<body;i++)
        if (bytes[i]!='\n' && (bytes[i]<32 || bytes[i]>126)) return WD_UPDATE_INVALID;
    char data[WD_MANIFEST_LIMIT+1];
    memcpy(data,bytes,body);
    data[body]=0;
    char *version=data+sizeof(header)-1,*end=strchr(version,'\n');
    if (!end || (size_t)(end-version)>=WD_VERSION_TEXT) return WD_UPDATE_INVALID;
    *end=0;
    if (!wd_version_number(version,&latest)) return WD_UPDATE_INVALID;

    WdPackage found={};
    const char *previous="";
    unsigned count=0;
    while (*++end) {
        char *row=end;
        end=strchr(row,'\n');
        if (!end || ++count>32 || strncmp(row,"file ",5)) return WD_UPDATE_INVALID;
        *end=0;
        char *name=row+5,*space=strchr(name,' ');
        if (!space || !label(name,(size_t)(space-name))) return WD_UPDATE_INVALID;
        *space=0;
        if (strcmp(previous,name)>=0) return WD_UPDATE_INVALID;
        previous=name;
        const char *p=space+1;
        unsigned length;
        unsigned char digest[WD_DIGEST_BYTES];
        if (!decimal(&p,' ',WD_PACKAGE_MAX,&length) || !length || strlen(p)!=sizeof(digest)*2 ||
            !decode((const unsigned char *)p,digest,sizeof(digest))) return WD_UPDATE_INVALID;
        if (strcmp(name,suffix)) continue;
        found.size=length;
        memcpy(found.sha256,digest,sizeof(digest));
        memcpy(found.version,version,strlen(version)+1);
        int n=snprintf(found.name,sizeof(found.name),"WallpaperDesk-%s-%s",version,suffix);
        if (n<=0 || (size_t)n>=sizeof(found.name)) return WD_UPDATE_INVALID;
    }
    if (!count) return WD_UPDATE_INVALID;
    if (!found.size) return WD_UPDATE_MISSING;
    *package=found;
    return latest>current ? WD_UPDATE_AVAILABLE : WD_UPDATE_CURRENT;
}

bool wd_package_url(const WdPackage *package,char *url,size_t capacity)
{
    if (!package || !package->size || !url || !capacity) return false;
    uint32_t number;
    if (!memchr(package->version,0,sizeof(package->version)) ||
        !memchr(package->name,0,sizeof(package->name)) || !wd_version_number(package->version,&number))
        return false;
    char prefix[48];
    int n=snprintf(prefix,sizeof(prefix),"WallpaperDesk-%s-",package->version);
    if (n<=0 || (size_t)n>=sizeof(prefix) || strncmp(package->name,prefix,(size_t)n) ||
        !label(package->name+n,strlen(package->name+n))) return false;
    n=snprintf(url,capacity,WD_RELEASES_URL "download/v%s/%s",package->version,package->name);
    return n>0 && (size_t)n<capacity;
}
