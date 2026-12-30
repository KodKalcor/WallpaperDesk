#include "album.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void album_take(WdOptions *to,WdOptions *from)
{
    if (to==from) return;
    wd_plan_release(&to->plan);
    to->plan=from->plan;
    memcpy(to->video,from->video,sizeof(to->video));
    wd_options_init(from);
}

bool album_open(WdOptions *draft,const char *playlist)
{
    WdOptions loaded;
    wd_options_init(&loaded);
    bool ok=playlist && wd_options_resolve(&loaded,playlist)==0;
    for (unsigned i=0;ok && i<loaded.plan.deck.count;i++) ok=loaded.plan.paths[i]!=nullptr;
    if (ok) album_take(draft,&loaded);
    wd_plan_release(&loaded.plan);
    return ok;
}

bool album_save(const WdOptions *draft,const char *file)
{
    if (!file || file[0]!='/') return false;
    const char *name=strrchr(file,'/');
    size_t dir=(size_t)(name-file);
    if (!name[1]) return false;
    char *folder=malloc(dir+1),*temp=malloc(dir+32);
    if (!temp || !folder) { free(temp); free(folder); return false; }
    memcpy(folder,file,dir);
    folder[dir]=0;
    snprintf(temp,dir+32,"%s/.wallpaperdesk-XXXXXX",folder);
    int fd=mkstemp(temp);
    bool ok=fd>=0 && wd_plan_write(&draft->plan,fd,folder) && !rename(temp,file);
    if (fd>=0 && !ok) unlink(temp);
    free(temp);
    free(folder);
    return ok;
}

static bool append(WdOptions *out,const WdOptions *source,unsigned i,unsigned minute)
{
    const WdStep *step=&source->plan.deck.steps[i];
    unsigned n=out->plan.deck.count;
    if (!wd_plan_add(&out->plan,source->plan.paths[i],step->seconds,minute,step->fit)) return false;
    out->video[n]=source->video[i];
    return true;
}

bool album_copy(WdOptions *out,const WdOptions *draft)
{
    WdOptions copy=*draft;
    copy.plan=(WdPlan){.mode=draft->plan.mode,.trigger=draft->plan.trigger};
    wd_deck_reset(&copy.plan.deck);
    for (unsigned i=0;i<draft->plan.deck.count;i++) {
        if (!append(&copy,draft,i,draft->plan.deck.steps[i].minute)) {
            wd_plan_release(&copy.plan);
            return false;
        }
    }
    wd_plan_release(&out->plan);
    *out=copy;
    return true;
}

static unsigned available(const WdPlan *p,unsigned minute)
{
    bool used[1440]={};
    for (unsigned i=0;i<p->deck.count;i++) used[p->deck.steps[i].minute]=true;
    minute%=1440;
    while (used[minute]) minute=(minute+1)%1440;
    return minute;
}

bool album_append(WdOptions *draft,const char *const *files,unsigned count)
{
    if (!count || count>WD_STEPS-draft->plan.deck.count) return false;
    WdOptions additional,copy;
    wd_options_init(&additional);
    wd_options_init(&copy);
    bool ok=true;
    for (unsigned i=0;ok && i<count;i++) ok=wd_plan_add(&additional.plan,files[i],0,0,WD_COVER);
    if (ok) ok=wd_options_resolve(&additional,nullptr)==0 && album_copy(&copy,draft);
    for (unsigned i=0;ok && i<count;i++) {
        unsigned minute=available(&copy.plan,copy.plan.deck.count*60);
        ok=append(&copy,&additional,i,minute);
    }
    if (ok) album_take(draft,&copy);
    wd_plan_release(&additional.plan);
    wd_plan_release(&copy.plan);
    return ok;
}

bool album_edit(WdOptions *draft,unsigned index,const char *seconds,const char *time,int fit)
{
    if (index>=draft->plan.deck.count || (unsigned)fit>=WD_FIT_COUNT) return false;
    int sec=wd_decimal(seconds,86400),minute=wd_plan_time(time);
    if (sec<0 || minute<0) return false;
    WdStep *step=&draft->plan.deck.steps[index];
    step->seconds=(unsigned)sec;
    step->minute=(unsigned)minute;
    step->fit=(WdFit)fit;
    return true;
}

static void swap(WdOptions *o,unsigned a,unsigned b)
{
    WdStep save=o->plan.deck.steps[a];
    o->plan.deck.steps[a]=o->plan.deck.steps[b];
    o->plan.deck.steps[b]=save;
    o->plan.deck.steps[a].asset=a+1;
    o->plan.deck.steps[b].asset=b+1;
    char *path=o->plan.paths[a];
    o->plan.paths[a]=o->plan.paths[b];
    o->plan.paths[b]=path;
    bool video=o->video[a];
    o->video[a]=o->video[b];
    o->video[b]=video;
}

bool album_move(WdOptions *draft,unsigned i,int direction)
{
    unsigned n=draft->plan.deck.count;
    if (i>=n || (direction!=1 && direction!=-1)) return false;
    if ((direction<0 && !i) || (direction>0 && i+1==n)) return false;
    swap(draft,i,direction<0 ? i-1 : i+1);
    return true;
}

bool album_repeat(WdOptions *draft,unsigned index)
{
    WdDeck *d=&draft->plan.deck;
    if (index>=d->count || d->count>=WD_STEPS) return false;
    unsigned minute=available(&draft->plan,d->steps[index].minute+1);
    if (!append(draft,draft,index,minute)) return false;
    for (unsigned i=d->count-1;i>index+1;i--) swap(draft,i,i-1);
    return true;
}

bool album_remove(WdOptions *draft,unsigned index)
{
    WdDeck *d=&draft->plan.deck;
    if (index>=d->count) return false;
    for (unsigned i=index;i+1<d->count;i++) swap(draft,i,i+1);
    d->count--;
    free(draft->plan.paths[d->count]);
    draft->plan.paths[d->count]=nullptr;
    draft->video[d->count]=false;
    return true;
}

bool album_order(WdOptions *draft,int mode)
{
    if ((unsigned)mode>=WD_PRESET_COUNT) return false;
    WdPlan *p=&draft->plan;
    if (mode==WD_DAILY && p->mode!=WD_DAILY && !wd_steps_valid(p->deck.steps,p->deck.count,WD_DAILY)) {
        for (unsigned i=0;i<p->deck.count;i++) p->deck.steps[i].minute=i*1440/p->deck.count;
    }
    return wd_plan_choose(p,mode);
}
