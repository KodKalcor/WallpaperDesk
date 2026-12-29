#pragma once
#include <dlfcn.h>
#include <stdio.h>

// Library names are compile-time constants only. Unlike a native pkgsrc
// build, a portable executable need not have an RPATH to /usr/pkg/lib.
static inline void *wd_shared_scope(const char *name,int scope)
{
    void *lib=dlopen(name,RTLD_NOW|scope);
#if defined(__NetBSD__) || defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__DragonFly__)
    static const char *const paths[]={
#if defined(__NetBSD__)
        "/usr/pkg/lib/","/usr/X11R7/lib/",
#elif defined(__OpenBSD__)
        "/usr/X11R6/lib/",
#endif
        "/usr/local/lib/"
    };
    for (size_t i=0;!lib && i<sizeof(paths)/sizeof(*paths);i++) {
        char file[128];
        int n=snprintf(file,sizeof(file),"%s%s",paths[i],name);
        if (n>0 && (size_t)n<sizeof(file)) lib=dlopen(file,RTLD_NOW|scope);
    }
#endif
    return lib;
}

static inline void *wd_shared(const char *name)
{
    return wd_shared_scope(name,RTLD_LOCAL);
}
