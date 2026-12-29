#include "files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// Never follow a path supplied in a portable document. Bind a leaf name only
// to an existing regular file in this app's Documents folder or bundle.
static const char *leaf(const char *path)
{
    if (!path) return nullptr;
    const char *name=path;
    for (;*path;path++) if (*path=='/' || *path=='\\') name=path+1;
    return !*name || !strcmp(name,".") || !strcmp(name,"..") || strchr(name,':') ? nullptr : name;
}

static char *join(const char *folder,const char *name)
{
    if (!name || !folder) return nullptr;
    size_t size=strlen(folder)+strlen(name)+2;
    char *result=malloc(size);
    struct stat s;
    if (result) {
        snprintf(result,size,"%s/%s",folder,name);
        if (!lstat(result,&s) && S_ISREG(s.st_mode)) return result;
        free(result);
    }
    return nullptr;
}

bool mobile_import(WdOptions *draft,const char *file,const char *documents,const char *examples)
{
    WdOptions loaded;
    wd_options_init(&loaded);
    bool ok=file && wd_read_plan(&loaded.plan,file);
    for (unsigned i=0;ok && i<loaded.plan.deck.count;i++) {
        const char *name=leaf(loaded.plan.paths[i]);
        char *path=join(documents,name);
        if (!path) path=join(examples,name);
        free(loaded.plan.paths[i]);
        loaded.plan.paths[i]=path;
        ok=path!=nullptr;
    }
    if (ok) ok=wd_options_resolve(&loaded,nullptr)==0;
    for (unsigned i=0;ok && i<loaded.plan.deck.count;i++) ok=loaded.plan.paths[i]!=nullptr;
    if (ok) {
        loaded.volume=draft->volume;
        ok=album_copy(draft,&loaded);
    }
    wd_plan_release(&loaded.plan);
    return ok;
}

bool mobile_export(const WdOptions *draft,const char *file)
{
    WdOptions portable;
    wd_options_init(&portable);
    portable.plan.mode=draft->plan.mode;
    portable.plan.trigger=draft->plan.trigger;
    bool ok=true;
    for (unsigned i=0;ok && i<draft->plan.deck.count;i++) {
        const char *path=draft->plan.paths[i];
        const char *name=leaf(path);
        if (!name) { ok=false; break; }
        for (unsigned j=0;j<i;j++) {
            if (!strcmp(name,portable.plan.paths[j]) && strcmp(path,draft->plan.paths[j])) {
                ok=false;
                break;
            }
        }
        const WdStep *step=&draft->plan.deck.steps[i];
        if (ok) ok=wd_plan_add(&portable.plan,name,step->seconds,step->minute,step->fit);
    }
    if (ok) ok=album_save(&portable,file);
    wd_plan_release(&portable.plan);
    return ok;
}
