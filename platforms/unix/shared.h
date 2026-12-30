#pragma once
#include <dlfcn.h>

static inline void *wd_shared_scope(const char *name,int scope)
{
    return dlopen(name,RTLD_NOW|scope);
}

static inline void *wd_shared(const char *name)
{
    return wd_shared_scope(name,RTLD_LOCAL);
}
