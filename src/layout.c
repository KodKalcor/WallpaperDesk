#include "control.h"
#include <stdlib.h>
#include <string.h>

// Resolve stable group IDs into current monitor indices. Only the owner holds
// process handles and a timer. No follower can accidentally start a decoder.
void wd_links(Link *links,const WdBinding *rows,int count)
{
    for (int i=0;i<count;i++) {
        const WdBinding *b=&rows[i];
        links[i]=(Link){.id=b->group,.mode=b->mode,.owner=i,.members=1u<<i};
        if (!b->group) continue;
        for (int j=0;j<i;j++) {
            if (links[j].id!=b->group || links[j].mode!=b->mode) continue;
            int first=links[j].owner;
            links[i].owner=first;
            links[first].members|=1u<<i;
            break;
        }
    }
    for (int i=0;i<count;i++) links[i].members=links[links[i].owner].members;
}

static WdBinding binding(WdAssignment a,const Link *link,const Show *show)
{
    WdBinding b={.asset=a};
    if (a.id) {
        b.mode=link->mode;
        b.group=link->id;
        if (show) b.playing=(WdPlayback){show->list.info.id,show->list.info.revision,
                                        wd_current(&show->sequence),show->sequence.seed,show->marker};
    }
    return b;
}

WdBinding wd_binding(int i)
{
    Link *l=&app.links[i];
    Slot *s=&app.slots[l->owner];
    return binding(s->saved,l,s->active);
}

HRESULT wd_group_write(int i,WdAssignment a,const Show *show)
{
    if (app.temporary) return S_OK;
    Link *l=&app.links[i];
    if (l->mode==WD_SINGLE && !show) return wd_store_assign(app.db,app.displays[i].key,a);
    WdBinding b=binding(a,l,show);
    if (l->mode==WD_SINGLE) return wd_list_play(app.db,app.displays[i].key,a,b.playing);
    WdBinding rows[WD_MAX_OUTPUTS]={};
    for (int j=0;j<app.count;j++) if (l->members&(1u<<j)) rows[j]=b;
    return wd_layout_write(app.db,app.displays,app.count,rows,l->members);
}

unsigned wd_group_volume(unsigned run)
{
    unsigned speaker=app.prefs.speaker;
    return app.prefs.sound && speaker<WD_MAX_OUTPUTS && (run&(1u<<speaker)) &&
        app.reactions[speaker]!=WD_RULE_MUTE ? app.prefs.volume : 0;
}

Route wd_route_for(Link *links,int i,WdKind kind,bool assigned,uint64_t now,bool record)
{
    Route r={.choice={WD_RELEASE,WD_EMPTY,0}};
    unsigned members=links[i].members;
    uint64_t deadline=0;
    for (int j=0;j<app.count;j++) {
        if (!(members&(1u<<j))) continue;
        WdFacts facts={.kind=kind,.manual=app.manual,.assigned=assigned,.online=app.displays[j].key[0]!=0,
            .locked=app.locked || app.disconnected || app.sleeping || app.display_off || app.safe,
            .covered=app.covered[j],.battery=app.battery,.saver=app.saver,
            .fullscreen=app.fullscreen,.prefs=app.prefs,.rule=app.reactions[j]};
        WdDecision d=wd_decide(&facts,now,record ? links[j].decision.deadline : 0);
        if (record) links[j].decision=d;
        if (d.action==WD_RUN) r.run|=1u<<j;
        if (d.action!=WD_RELEASE) r.retain|=1u<<j;
        if (d.action==WD_HOLD && d.deadline && (!deadline || deadline>d.deadline)) deadline=d.deadline;
        if (i==j || d.action<r.choice.action) r.choice=d;
    }
    // A held panel can expire while another member is still playing.
    r.choice.deadline=deadline;
    return r;
}

HRESULT wd_stage(int i,Slot *slot,Link *links,WdAssignment a,unsigned run)
{
    WdSource *source=calloc(1,sizeof(*source));
    if (!source) return E_OUTOFMEMORY;
    HRESULT hr=wd_store_get(app.db,a.id,source);
    if (SUCCEEDED(hr)) {
        WdLaunch o={.mode=app.headless ? WD_MODE_TEST : WD_MODE_DESKTOP,
            .bounds=app.displays[i].bounds,.fit=a.fit,.matte=a.matte,.fps=wd_limit(app.prefs),.gpu=app.prefs.gpu,
            .group={.mode=links[i].mode,.mask=links[i].members},.active=run,
            .translucent=slot->transition};
        if (source->kind==WD_VIDEO && !slot->pending && slot->resume_at>0 &&
            a.id==slot->saved.id && !memcmp(&source->stamp,&slot->resume_stamp,sizeof(source->stamp)))
            o.resume_at=slot->resume_at;
        if (source->kind==WD_VIDEO && source->duration>0 && slot->pending) {
            uint64_t at=slot->catching_up ? slot->seek_ms :
                slot->early && slot->active ? slot->active->restore_intro : 0;
            uint64_t length=(uint64_t)source->duration/WD_MS_100NS;
            if (at && length) o.resume_at=(int64_t)(at%length)*WD_MS_100NS;
            if (slot->catching_up)
                o.media_origin_ms=(int64_t)slot->hidden.since-(int64_t)at;
            else if (at && slot->transition && slot->blend.end.running)
                o.media_origin_ms=(int64_t)slot->blend.end.deadline-(int64_t)slot->blend.span;
        }
        for (int j=0;j<app.count;j++) if (o.group.mask&(1u<<j)) o.group.panels[j]=app.displays[j].bounds;
        hr=wd_child_open(&slot->stage,app.job,source,o);
    }
    free(source);
    return hr;
}

// Older catalogs can contain the duration of a padded AAC track. Learn
// the video interval when its decoder opens, including repeated uses of
// this asset. No library scan or write is needed on the controller thread.
bool wd_show_media(Show *show,const WdSource *source)
{
    if (!show || source->kind!=WD_VIDEO || source->duration<WD_MS_100NS) return false;
    uint64_t duration=(uint64_t)source->duration/WD_MS_100NS;
    bool changed=false;
    for (unsigned i=0;i<show->list.info.count;i++) {
        if (show->list.steps[i].asset!=source->id || show->list.media_ms[i]==duration) continue;
        show->list.media_ms[i]=duration;
        changed=true;
    }
    return changed;
}

void wd_show_start(Slot *s)
{
    Show *show=s->active;
    if (!show || show->list.info.trigger!=WD_TIMED) return;
    if (s->player.shared) wd_show_media(show,&s->player.shared->source);
    if (show->preserve) show->preserve=false;
    else if (!show->timer.left && !show->timer.running && s->player.shared) {
        const WdStep *step=&show->list.steps[wd_current(&show->sequence)];
        uint64_t media=(uint64_t)s->player.shared->source.duration/WD_MS_100NS;
        show->duration=show->list.info.mode==WD_DAILY ? WD_DAY :
            wd_step_ms(step->seconds,s->kind==WD_VIDEO,media);
        wd_timer_set(&show->timer,show->duration);
    }
}

static void dispose(LayoutChange *change)
{
    if (!change) return;
    for (int i=0;i<WD_MAX_OUTPUTS;i++) wd_reset_slot(&change->slots[i]);
    free(change);
}

void wd_layout_cancel(HRESULT reason)
{
    LayoutChange *change=app.change;
    if (!change) return;
    if (FAILED(reason)) {
        if (change->temporary) {
            app.profile_failed=true;
            if (app.temporary) app.restore_base=true;
        }
        for (int i=0;i<app.count;i++) if (change->mask&(1u<<i))
            app.slots[app.links[i].owner].error=reason;
    }
    app.change=nullptr;
    dispose(change);
    app.refresh=true;
}

static HRESULT prepare_slot(LayoutChange *change,int i)
{
    WdBinding b=change->rows[i];
    Slot *s=&change->slots[i];
    if (b.playing.id) {
        HRESULT hr=wd_show_load(b.playing,b.asset.id,&s->active);
        if (FAILED(hr)) return hr;
        int pos=wd_current(&s->active->sequence);
        if (pos<0) return WD_E_LIST;
        WdStep *step=&s->active->list.steps[pos];
        b.asset=(WdAssignment){.id=step->asset,.fit=step->fit};
    }
    if (!b.asset.id) return S_OK;
    WdSource *source=calloc(1,sizeof(*source));
    if (!source) return E_OUTOFMEMORY;
    HRESULT hr=wd_store_get(app.db,b.asset.id,source);
    if (SUCCEEDED(hr) && wd_changed(source)) hr=WD_E_MOVED;
    if (SUCCEEDED(hr)) {
        s->saved=b.asset;
        s->kind=source->kind;
        WdBinding ready=binding(s->saved,&change->links[i],s->active);
        for (int j=0;j<app.count;j++) if (change->links[j].owner==i) change->rows[j]=ready;
    }
    free(source);
    return hr;
}

static HRESULT plan(LayoutChange *change,const WdCommand *c,bool edit)
{
    unsigned selected=c->members;
    WdBinding *rows=change->rows;
    Link base[WD_MAX_OUTPUTS]={};
    Link *before=app.links;
    if (edit || (change->temporary && app.temporary)) {
        unsigned mask=0;
        HRESULT hr=wd_layout_read(app.db,app.displays,app.count,0,rows,&mask);
        if (FAILED(hr)) return hr;
        wd_links(base,rows,app.count);
        before=base;
    } else for (int i=0;i<app.count;i++) rows[i]=wd_binding(i);
    if (edit && c->op==WD_CLEAR_ALL) {
        for (int i=0;i<app.count;i++) if (app.displays[i].key[0]) {
            selected|=1u<<i;
            rows[i]=(WdBinding){};
        }
    } else if (edit && c->op!=WD_PROFILE && c->op!=WD_GROUP) {
        if (c->index<0 || c->index>=app.count) return WD_E_DISPLAY;
        int i=before[c->index].owner;
        selected=before[i].members;
        WdBinding b=rows[i];
        switch (c->op) {
        case WD_SET:
            b.playing=(WdPlayback){};
            b.asset=c->asset;
            break;
        case WD_PLAY_LIST:
            b.playing=(WdPlayback){.id=c->asset.id};
            break;
        case WD_STOP_LIST:
            if (!b.playing.id) return WD_E_REJECT;
            b.playing=(WdPlayback){};
            break;
        case WD_CLEAR: b=(WdBinding){}; break;
        default: return E_INVALIDARG;
        }
        for (int j=0;j<app.count;j++) if (selected&(1u<<j)) rows[j]=b;
    } else if (c->op==WD_PROFILE) {
        WdBinding saved[WD_MAX_OUTPUTS]={};
        HRESULT hr=wd_layout_read(app.db,app.displays,app.count,c->asset.id,saved,&selected);
        if (FAILED(hr)) return hr;
        change->profile=c->asset.id;
        // A missing assignment on a connected display means the system
        // wallpaper. Restore that blank too when the foreground rule ends.
        if (!c->asset.id && change->temporary) {
            for (int i=0;i<app.count;i++) if (app.displays[i].key[0]) selected|=1u<<i;
        }
        // A stored group represents a snapshot. Reusing the live token could
        // also change a monitor that did not belong to the saved layout.
        for (int i=0;i<app.count;i++) if (selected&(1u<<i)) {
            rows[i]=saved[i];
            if (saved[i].group) {
                rows[i].group=wd_group_id();
                for (int j=0;j<i;j++) if (saved[j].group==saved[i].group) {
                    rows[i].group=rows[j].group;
                    break;
                }
            }
        }
    } else {
        if (!selected || selected>=(1u<<app.count) || c->index>=app.count) return WD_E_DISPLAY;
        WdBinding target=rows[c->index];
        if (c->asset.id) {
            target=(WdBinding){};
            if (c->list) target.playing.id=c->asset.id;
            else target.asset=c->asset;
        }
        if (c->layout!=WD_SINGLE && !target.asset.id && !target.playing.id) return WD_E_REJECT;
        target.mode=c->layout;
        target.group=c->layout==WD_SINGLE ? 0 : wd_group_id();
        for (int i=0;i<app.count;i++) if (selected&(1u<<i)) {
            if (c->layout==WD_SINGLE && !c->asset.id) {
                rows[i].mode=WD_SINGLE;
                rows[i].group=0;
            } else rows[i]=target;
        }
    }
    if (!selected) return WD_E_DISPLAY;
    unsigned affected=selected;
    for (int i=0;i<app.count;i++) {
        if (selected&(1u<<i)) affected|=before[i].members;
        if (change->temporary && app.temporary && app.displays[i].key[0]) affected|=1u<<i;
    }
    change->mask=affected;
    wd_links(change->links,rows,app.count);
    for (int i=0;i<app.count;i++) if (affected&(1u<<i)) {
        Link *l=&change->links[i];
        if (!app.displays[i].key[0] || (l->members&~affected)) return WD_E_DISPLAY;
        if (l->members==(1u<<i)) {
            l->mode=rows[i].mode=WD_SINGLE;
            l->id=rows[i].group=0;
        }
        if (l->owner==i) {
            HRESULT hr=prepare_slot(change,i);
            if (FAILED(hr)) return hr;
        }
    }
    return S_OK;
}

// User edits during a temporary scene go straight to the saved base. The
// active rule can then end, change or disappear without overwriting them.
HRESULT wd_base_edit(const WdCommand *c)
{
    if (!app.count || (c->topology && c->topology!=app.topology)) return WD_E_DISPLAY;
    LayoutChange *edit=calloc(1,sizeof(*edit));
    if (!edit) return E_OUTOFMEMORY;
    HRESULT hr=plan(edit,c,true);
    if (SUCCEEDED(hr)) hr=wd_layout_write(app.db,app.displays,app.count,edit->rows,edit->mask);
    dispose(edit);
    if (SUCCEEDED(hr) && app.change && app.change->temporary) wd_layout_cancel(S_OK);
    return hr;
}

HRESULT wd_layout_request(const WdCommand *c,bool temporary)
{
    if (!app.count || (c->topology && c->topology!=app.topology)) return WD_E_DISPLAY;
    LayoutChange *change=calloc(1,sizeof(*change));
    if (!change) return E_OUTOFMEMORY;
    change->temporary=temporary;
    HRESULT hr=plan(change,c,false);
    if (FAILED(hr)) { dispose(change); return hr; }
    wd_layout_cancel(S_OK);
    for (int i=0;i<app.count;i++) if ((change->mask&(1u<<i)) && owner(i)) {
        wd_clear_stage(&app.slots[i]);
        app.slots[i].error=S_OK;
    }
    app.change=change;
    app.rescan=true;
    app.refresh=true;
    return S_OK;
}

// Prepare replacements while the old windows stay visible. A failed stage or
// transaction releases only the candidates. The message loop never waits here.
void wd_layout_pump(uint64_t now)
{
    LayoutChange *change=app.change;
    if (!change) return;
    bool waiting=false,assigned=false,runnable=false;
    Route routes[WD_MAX_OUTPUTS]={};
    for (int i=0;i<app.count;i++) {
        if (!(change->mask&(1u<<i)) || change->links[i].owner!=i) continue;
        Slot *s=&change->slots[i];
        if (!s->saved.id) continue;
        assigned=true;
        Route route=wd_route_for(change->links,i,s->kind,true,now,true);
        routes[i]=route;
        s->decision=route.choice;
        if (!route.run) {
            wd_child_close(&s->stage,false);
            continue;
        }
        runnable=true;
        HRESULT hr=S_OK;
        if (!s->stage.process) {
            hr=wd_stage(i,s,change->links,s->saved,route.run);
            if (FAILED(hr)) { wd_layout_cancel(hr); return; }
            waiting=true;
            continue;
        }
        if (wd_failed(&s->stage,&hr)) { wd_layout_cancel(hr); return; }
        if (now>s->stage.started+WD_READY_MS) { wd_layout_cancel(WD_E_TIMEOUT); return; }
        if (s->stage.shared->state!=WD_PREPARED && s->stage.shared->state!=WD_PLAYING) waiting=true;
    }
    if (waiting || (assigned && !runnable && (!change->temporary || app.manual==WD_PAUSE))) return;
    for (int i=0;i<app.count;i++) {
        WdChild *child=&change->slots[i].stage;
        if (!child->process) continue;
        wd_child_route(child,routes[i].run,routes[i].retain,wd_limit(app.prefs));
        if (child->shared->state!=WD_PLAYING) waiting=true;
    }
    if (waiting) return;
    // A profile may have waited through a pause or lock. Recheck even the
    // currently covered outputs before committing a multi-display snapshot.
    for (int i=0;i<app.count;i++) {
        Slot *s=&change->slots[i];
        if (!s->saved.id) continue;
        WdSource *source=calloc(1,sizeof(*source));
        HRESULT hr=source ? wd_store_get(app.db,s->saved.id,source) : E_OUTOFMEMORY;
        if (SUCCEEDED(hr) && (wd_changed(source) || source->kind!=s->kind ||
            (s->stage.shared && memcmp(&source->stamp,&s->stage.shared->source.stamp,sizeof(source->stamp))!=0)))
            hr=WD_E_MOVED;
        free(source);
        if (FAILED(hr)) { wd_layout_cancel(hr); return; }
    }
    if (!change->temporary) {
        HRESULT hr=wd_layout_write(app.db,app.displays,app.count,change->rows,change->mask);
        if (FAILED(hr)) { wd_layout_cancel(hr); return; }
    }
    for (int i=0;i<app.count;i++) if (change->mask&(1u<<i)) {
        wd_reset_slot(&app.slots[i]);
        app.links[i]=change->links[i];
        Slot *s=&app.slots[i];
        *s=change->slots[i];
        s->player=s->stage;
        s->stage=(WdChild){};
        wd_show_start(s);
        if (s->player.process && s->kind==WD_VIDEO)
            wd_child_volume(&s->player,wd_group_volume(routes[i].run));
    }
    app.temporary=change->temporary ? change->profile : 0;
    app.change=nullptr;
    free(change);
    app.refresh=true;
}
