#include "native.h"
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

Apple oc;

static bool load(const char *path)
{
    if (dlopen(path,RTLD_NOW|RTLD_GLOBAL)) return true;
    fprintf(stderr,"Cannot open %s\n",path);
    return false;
}

static bool symbol(const char *name,void *destination)
{
    void *p=dlsym(RTLD_DEFAULT,name);
    if (!p) { fprintf(stderr,"Missing API %s\n",name); return false; }
    static_assert(sizeof(Method)==sizeof(void *));
    memcpy(destination,&p,sizeof(p));
    return true;
}

Obj wd_constant(const char *name)
{
    Obj *value=dlsym(RTLD_DEFAULT,name);
    return value ? *value : nullptr;
}

#define LIB(name) "/System/Library/Frameworks/" #name ".framework/" #name
#define LOAD(field,name) if (!symbol(#name,&oc.field)) return false

bool wd_apple_init(void)
{
    if (!load("/usr/lib/libobjc.A.dylib") || !load(LIB(Foundation)) || !load(LIB(CoreGraphics)) ||
        !load(LIB(QuartzCore)) || !load(LIB(ImageIO)) || !load(LIB(AVFoundation))) return false;
#ifdef WD_IOS
    if (!load(LIB(UIKit)) || !load(LIB(UniformTypeIdentifiers))) return false;
#else
    if (!load(LIB(AppKit))) return false;
    LOAD(level,CGWindowLevelForKey);
#endif
    LOAD(home,NSHomeDirectory);
    LOAD(send,objc_msgSend);
#if defined(__x86_64__)
    LOAD(stret,objc_msgSend_stret);
#endif
    LOAD(class_named,objc_getClass);
    LOAD(selector,sel_registerName);
    LOAD(allocate_class,objc_allocateClassPair);
    LOAD(protocol,objc_getProtocol);
    LOAD(adopt,class_addProtocol);
    LOAD(register_class,objc_registerClassPair);
    LOAD(add_method,class_addMethod);
    LOAD(image_source,CGImageSourceCreateWithURL);
    LOAD(thumbnail,CGImageSourceCreateThumbnailAtIndex);
    LOAD(image_width,CGImageGetWidth);
    LOAD(image_height,CGImageGetHeight);
    LOAD(release_cf,CFRelease);
    oc.thumbnail_size=wd_constant("kCGImageSourceThumbnailMaxPixelSize");
    oc.transform=wd_constant("kCGImageSourceCreateThumbnailWithTransform");
    oc.always=wd_constant("kCGImageSourceCreateThumbnailFromImageAlways");
    oc.cache=wd_constant("kCGImageSourceShouldCacheImmediately");
    oc.resize=wd_constant("AVLayerVideoGravityResize");
    return oc.thumbnail_size && oc.transform && oc.always && oc.cache && oc.resize &&
        CLS("AVPlayerLayer") && CLS("AVPlayer") && CLS("CALayer");
}

Obj wd_make_class(const char *base,const char *name)
{
    Obj parent=CLS(base);
    return parent ? oc.allocate_class(parent,name,0) : nullptr;
}

bool wd_method(Obj cls,const char *name,Method imp,const char *encoding)
{
    return cls && oc.add_method(cls,SEL(name),imp,encoding);
}

bool wd_adopt(Obj cls,const char *protocol)
{
    Obj required=oc.protocol(protocol);
    return cls && required && oc.adopt(cls,required);
}

// Intel uses a separate message entry point for these large return values.
// arm64 passes the hidden result address through x8 and uses objc_msgSend.
#define LARGE(type,obj,s) \
    type result={}; \
    if (!(obj)) return result; \
    LARGE_RETURN(type,obj,s)
#if defined(__x86_64__)
#define LARGE_RETURN(type,obj,s) \
    ((void (*)(type *,Obj,Sel))oc.stret)(&result,obj,SEL(s)); \
    return result;
#else
#define LARGE_RETURN(type,obj,s) return A0(type,obj,s);
#endif

Box wd_box(Obj obj,const char *selector)
{
    LARGE(Box,obj,selector)
}

WdTransform wd_transform_of(Obj obj,const char *selector)
{
    LARGE(WdTransform,obj,selector)
}

MediaTime wd_time_of(Obj obj,const char *selector)
{
    LARGE(MediaTime,obj,selector)
}

MediaTime wd_duration(Obj item)
{
    return wd_time_of(item,"duration");
}

Obj wd_string(const char *text)
{
    return A1(Obj,CLS("NSString"),"stringWithUTF8String:",const char *,text ? text : "");
}

Obj wd_file_url(const char *path)
{
    Obj file=wd_string(path);
    return file ? A1(Obj,CLS("NSURL"),"fileURLWithPath:",Obj,file) : nullptr;
}

Obj wd_media_asset(const char *path)
{
    Obj url=path && *path=='/' ? wd_file_url(path) : nullptr;
    Obj key=wd_constant("AVURLAssetReferenceRestrictionsKey");
    // AVAssetReferenceRestrictionForbidAll confines every referenced
    // media track to the selected local container.
    Obj value=A1(Obj,CLS("NSNumber"),"numberWithUnsignedLong:",unsigned long,0xffff);
    if (!url || !key || !value) return nullptr;
    Obj options=A2(Obj,CLS("NSDictionary"),"dictionaryWithObject:forKey:",Obj,value,Obj,key);
    return options ? A2(Obj,CLS("AVURLAsset"),"URLAssetWithURL:options:",Obj,url,Obj,options) : nullptr;
}

Obj wd_keep(Obj obj) { return GET(obj,"retain"); }
void wd_drop(Obj obj) { ACTION(obj,"release"); }

void wd_watch(Obj center,Obj observer,const char *event,const char *method,Obj object)
{
    Obj name=wd_constant(event);
    if (name) A4(void,center,"addObserver:selector:name:object:",Obj,observer,Sel,SEL(method),Obj,name,Obj,object);
}
