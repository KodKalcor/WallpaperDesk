#include "plasma.h"
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef WD_DBUS

#define SERVICE "io.github.kodkalcor.WallpaperDesk"
#define OBJECT "/io/github/kodkalcor/WallpaperDesk"
#define INTERFACE SERVICE ".Desktop1"
#define CLIENTS 32

typedef struct {
    char sender[256],token[96];
    bool active,covered;
    unsigned rejected;
} Client;

typedef struct {
    unsigned id;
    int index;
    char *uri;
    bool ready;
    unsigned duration,revision;
    uint64_t position,started;
} Frame;

static struct {
    const WdOptions *options;
    DBusConnection *bus;
    Client clients[CLIENTS];
    Frame current,next;
    unsigned counter;
    int volume,blend;
    bool paused,manual,dirty;
} desk;

static void send_message(DBusMessage *m)
{
    if (!m) return;
    wd_bus.dbus_connection_send(desk.bus,m,nullptr);
    wd_bus.dbus_message_unref(m);
}

static void refresh(void)
{
    if (desk.bus && desk.dirty) {
        desk.dirty=false;
        // Never send a filename in a broadcast. Only views which ask for a
        // snapshot on this user's session bus receive a local file URL.
        send_message(wd_bus.dbus_message_new_signal(OBJECT,INTERFACE,"refreshed"));
    }
}

static Client *speaker(void)
{
    for (unsigned i=0;i<CLIENTS;i++) if (desk.clients[i].active) return &desk.clients[i];
    return nullptr;
}

static void watch(const char *sender,bool add)
{
    char filter[400];
    // Only bus-assigned unique names can appear in the signal match.
    if (*sender!=':' || strspn(sender,":abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_")
        !=strlen(sender)) return;
    snprintf(filter,sizeof(filter),"type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
             "member='NameOwnerChanged',arg0='%s'",sender);
    if (add) wd_bus.dbus_bus_add_match(desk.bus,filter,nullptr);
    else wd_bus.dbus_bus_remove_match(desk.bus,filter,nullptr);
}

static void remove_view(Client *c)
{
    bool playing=c==speaker();
    watch(c->sender,false);
    *c=(Client){};
    if (playing) desk.dirty=true;
}

static Client *find(const char *sender,const char *token)
{
    for (unsigned i=0;i<CLIENTS;i++) {
        Client *c=desk.clients+i;
        if (!strcmp(sender,c->sender) && !strcmp(token,c->token)) return c;
    }
    return nullptr;
}

static Client *view(const char *sender,const char *token,const char *output,const char *status)
{
    if (!*token || strlen(token)>=sizeof(desk.clients[0].token) ||
        strlen(sender)>=sizeof(desk.clients[0].sender) || strlen(output)>=WD_DISPLAY) return nullptr;
    Client *c=find(sender,token);
    bool visible=!strcmp(status,"visible"),covered=!strcmp(status,"covered");
    if ((!visible && !covered && strcmp(status,"hidden")) ||
        (strcmp(desk.options->output,"*") && strcmp(desk.options->output,output))) {
        if (c) remove_view(c);
        return nullptr;
    }
    if (!c) {
        for (unsigned i=0;i<CLIENTS;i++) if (!desk.clients[i].sender[0]) {
            c=desk.clients+i;
            strcpy(c->token,token);
            strcpy(c->sender,sender);
            watch(sender,true);
            break;
        }
    }
    if (c) {
        Client *before=speaker();
        c->covered=covered;
        c->active=visible || (covered && !desk.options->auto_pause);
        if (before!=speaker()) desk.dirty=true;
    }
    return c;
}

static bool reply(DBusMessage *call,const char *value)
{
    if (wd_bus.dbus_message_get_no_reply(call)) return true;
    DBusMessage *out=wd_bus.dbus_message_new_method_return(call);
    if (!out) return false;
    if (!wd_bus.dbus_message_append_args(out,DBUS_TYPE_STRING,&value,DBUS_TYPE_INVALID)) {
        wd_bus.dbus_message_unref(out);
        return false;
    }
    send_message(out);
    return true;
}

static int describe(char *text,size_t capacity,const Frame *f)
{
    const WdOptions *o=desk.options;
    uint64_t now=wd_now_ms();
    uint64_t elapsed=f->started && now>f->started ? now-f->started : 0;
    uint64_t position=f->duration ? wd_media_after(f->position,elapsed,f->duration) : f->position;
    // uri contains only ASCII unreserved characters, slashes, ':' and %HH.
    return snprintf(text,capacity,"\"id\":%u,\"video\":%d,\"fit\":%d,\"position\":%u,"
                    "\"playing\":%d,\"seek\":%u,\"url\":\"%s\"",f->id,o->video[f->index],
                    (int)o->plan.deck.steps[f->index].fit,(unsigned)position,f->started!=0,f->revision,f->uri);
}

static bool snapshot(DBusMessage *m,const char *sender)
{
    const char *token,*screen,*status;
    if (!wd_bus.dbus_message_get_args(m,nullptr,DBUS_TYPE_STRING,&token,DBUS_TYPE_STRING,&screen,
                                      DBUS_TYPE_STRING,&status,DBUS_TYPE_INVALID)) return false;
    Client *c=view(sender,token,screen,status);
    const Frame *f=desk.next.id ? &desk.next : &desk.current;
    if (!c || !f->id) return reply(m,"{}");
    const WdOptions *o=desk.options;
    bool live=f==&desk.current;
    bool hold=desk.paused || !c->active;
    int gain=!hold && c==speaker() ? desk.volume : 0;
    bool pair=!live && desk.current.id;
    size_t size=strlen(f->uri)+512+(pair ? strlen(desk.current.uri) : 0);
    char *data=malloc(size);
    if (!data) return false;
    int n=snprintf(data,size,"{\"hold\":%d,\"live\":%d,\"gain\":%d,\"unload\":%d,\"blend\":%d,",
                   hold,live,gain,desk.manual ? 0 : o->unload_seconds,desk.blend);
    bool ok=false;
    if (n<=0 || (size_t)n>=size) goto done;
    size_t at=(size_t)n;
    n=describe(data+at,size-at,f);
    if (n<=0 || (size_t)n>=size-at) goto done;
    at+=(size_t)n;
    if (pair) {
        static const char prefix[]=",\"base\":{";
        if (size-at<=sizeof(prefix)) goto done;
        memcpy(data+at,prefix,sizeof(prefix)-1);
        at+=sizeof(prefix)-1;
        n=describe(data+at,size-at,&desk.current);
        if (n<=0 || (size_t)n>=size-at) goto done;
        at+=(size_t)n;
        data[at++]='}';
    }
    if (size-at<2) goto done;
    data[at++]='}';
    data[at]=0;
    ok=reply(m,data);
done:
    free(data);
    return ok;
}

static bool report(DBusMessage *m,const char *sender)
{
    const char *token,*key,*result,*length;
    if (!wd_bus.dbus_message_get_args(m,nullptr,DBUS_TYPE_STRING,&token,DBUS_TYPE_STRING,&key,
                                      DBUS_TYPE_STRING,&result,DBUS_TYPE_STRING,&length,DBUS_TYPE_INVALID)) return false;
    Client *c=find(sender,token);
    int id=wd_decimal(key,INT32_MAX),ms=wd_decimal(length,WD_DAY);
    Frame *f=&desk.next;
    if (id>0 && (unsigned)id==desk.current.id) f=&desk.current;
    if (!c || id<=0 || f->id!=(unsigned)id || ms<0) return reply(m,"stale");
    if (!strcmp(result,"ready")) {
        c->rejected=0;
        if (!f->ready) {
            f->duration=(unsigned)ms;
            f->ready=true;
        }
    } else if (!strcmp(result,"error")) c->rejected=f->id;
    else return false;
    return reply(m,"ok");
}

static void message(DBusMessage *m)
{
    const char *sender=wd_bus.dbus_message_get_sender(m);
    if (!sender) return;
    if (wd_bus.dbus_message_is_signal(m,DBUS_INTERFACE_DBUS,"NameOwnerChanged") &&
        wd_bus.dbus_message_has_sender(m,DBUS_SERVICE_DBUS)) {
        const char *name,*before,*after;
        if (wd_bus.dbus_message_get_args(m,nullptr,DBUS_TYPE_STRING,&name,DBUS_TYPE_STRING,&before,
                                         DBUS_TYPE_STRING,&after,DBUS_TYPE_INVALID) && !*after)
            for (unsigned i=0;i<CLIENTS;i++) {
                Client *c=desk.clients+i;
                if (c->sender[0] && !strcmp(c->sender,name)) remove_view(c);
            }
        return;
    }
    if (wd_bus.dbus_message_get_type(m)!=DBUS_MESSAGE_TYPE_METHOD_CALL) return;
    bool valid=false;
    if (wd_bus.dbus_message_has_path(m,OBJECT)) {
        if (wd_bus.dbus_message_is_method_call(m,INTERFACE,"State")) valid=snapshot(m,sender);
        if (wd_bus.dbus_message_is_method_call(m,INTERFACE,"Report")) valid=report(m,sender);
    }
    if (!valid && !wd_bus.dbus_message_get_no_reply(m))
        send_message(wd_bus.dbus_message_new_error(m,DBUS_ERROR_INVALID_ARGS,"Unknown WallpaperDesk request"));
}

int wd_plasma_open(const WdOptions *options)
{
    const char *address=getenv("DBUS_SESSION_BUS_ADDRESS");
    if (!address || !*address || !wd_bus_load() || desk.bus) return -1;
    desk.bus=wd_bus.dbus_bus_get_private(DBUS_BUS_SESSION,nullptr);
    if (!desk.bus) return -1;
    wd_bus.dbus_connection_set_exit_on_disconnect(desk.bus,false);
    int fd=-1;
    if (wd_bus.dbus_bus_request_name(desk.bus,SERVICE,DBUS_NAME_FLAG_DO_NOT_QUEUE,nullptr)
        !=DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER || !wd_bus.dbus_connection_get_unix_fd(desk.bus,&fd)) {
        wd_plasma_close();
        return -1;
    }
    desk.options=options;
    desk.volume=options->volume;
    return fd;
}

void wd_plasma_close(void)
{
    if (!desk.bus) return;
    free(desk.current.uri);
    free(desk.next.uri);
    wd_bus.dbus_connection_close(desk.bus);
    wd_bus.dbus_connection_unref(desk.bus);
    memset(&desk,0,sizeof(desk));
}

bool wd_plasma_pending(void)
{
    refresh();
    return desk.bus && wd_bus.dbus_connection_get_outgoing_size(desk.bus)>0;
}

bool wd_plasma_dispatch(void)
{
    if (!desk.bus || !wd_bus.dbus_connection_read_write(desk.bus,0)) return false;
    DBusMessage *m;
    while ((m=wd_bus.dbus_connection_pop_message(desk.bus))) {
        message(m);
        wd_bus.dbus_message_unref(m);
    }
    return true;
}

bool wd_plasma_hidden(void) { return desk.bus && !speaker(); }

void wd_plasma_settings(void)
{
    if (!desk.bus) return;
    for (unsigned i=0;i<CLIENTS;i++) if (desk.clients[i].covered)
        desk.clients[i].active=!desk.options->auto_pause;
    desk.dirty=true;
}

void wd_plasma_set(bool paused,bool manual,int gain)
{
    if (!desk.bus || (paused==desk.paused && manual==desk.manual && gain==desk.volume)) return;
    desk.paused=paused;
    desk.manual=manual;
    desk.volume=gain;
    desk.dirty=true;
}

unsigned wd_plasma_prepare(int index,uint64_t position)
{
    if (!desk.bus || desk.next.id || index<0 || (unsigned)index>=desk.options->plan.deck.count) return 0;
    const char *path=desk.options->plan.paths[index];
    if (!path || path[0]!='/') return 0;
    char *uri=malloc(strlen(path)*3+8);
    if (!uri) return 0;
    strcpy(uri,"file://");
    char *end=uri+7;
    for (const unsigned char *p=(const unsigned char *)path;*p;p++) {
        if ((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9') ||
            strchr("/_.~-",*p)) *end++=(char)*p;
        else { snprintf(end,4,"%%%02X",*p); end+=3; }
    }
    *end=0;
    if (++desk.counter>INT32_MAX) desk.counter=1;
    desk.next=(Frame){.id=desk.counter,.index=index,.uri=uri,.position=position};
    desk.blend=WD_STAY;
    desk.dirty=true;
    return desk.next.id;
}

void wd_plasma_clock(unsigned id,uint64_t position,uint64_t started)
{
    Frame *f=id==desk.next.id ? &desk.next : &desk.current;
    if (!id || id!=f->id) return;
    f->position=position;
    f->started=started;
    desk.dirty=true;
}

void wd_plasma_seek(unsigned id,uint64_t position)
{
    Frame *f=id==desk.next.id ? &desk.next : &desk.current;
    if (!id || id!=f->id || position>=WD_DAY) return;
    ++f->revision;
    wd_plasma_clock(id,position,0);
}

// Keep file URLs in private State replies. A transition tick carries just
// two generation numbers and the same Q16 amount used for audio.
void wd_plasma_blend(unsigned from,unsigned to,unsigned weight)
{
    if (!from || !to || from!=desk.current.id || to!=desk.next.id || weight>WD_UNITY ||
        desk.blend==(int)weight) return;
    if (desk.blend<0) desk.dirty=true;
    desk.blend=(int)weight;
    DBusMessage *event=wd_bus.dbus_message_new_signal(OBJECT,INTERFACE,"blend");
    if (!event) return;
    dbus_int32_t a=(dbus_int32_t)from,b=(dbus_int32_t)to,w=(dbus_int32_t)weight;
    if (!wd_bus.dbus_message_append_args(event,DBUS_TYPE_INT32,&a,DBUS_TYPE_INT32,&b,
                                          DBUS_TYPE_INT32,&w,DBUS_TYPE_INVALID)) {
        wd_bus.dbus_message_unref(event);
        return;
    }
    send_message(event);
}

bool wd_plasma_update(unsigned id,bool *ready,uint64_t *duration,uint64_t *deadline,uint64_t now)
{
    Frame *f=desk.next.id==id ? &desk.next : &desk.current;
    if (!id || id!=f->id) return false;
    bool visible=false,accepted=false;
    for (unsigned i=0;i<CLIENTS;i++) if (desk.clients[i].active) {
        visible=true;
        if (desk.clients[i].rejected!=id) accepted=true;
    }
    if (visible && !accepted) return false;
    if (!visible || desk.paused) *deadline=UINT64_MAX;
    else if (*deadline==UINT64_MAX) *deadline=now+20000;
    *ready=f->ready && (f==&desk.current || (!desk.paused && visible));
    *duration=f->duration;
    return true;
}

void wd_plasma_activate(unsigned id)
{
    if (!id || desk.next.id!=id) return;
    free(desk.current.uri);
    desk.current=desk.next;
    desk.next=(Frame){};
    desk.blend=WD_STAY;
    desk.dirty=true;
}

void wd_plasma_drop(unsigned id)
{
    if (!id) return;
    Frame *f=desk.next.id==id ? &desk.next : &desk.current;
    if (f->id==id) {
        free(f->uri);
        *f=(Frame){};
        desk.blend=WD_STAY;
        desk.dirty=true;
    }
}

#else
int wd_plasma_open(const WdOptions *o) { (void)o; return -1; }
void wd_plasma_close(void) {}
bool wd_plasma_pending(void) { return false; }
bool wd_plasma_dispatch(void) { return false; }
bool wd_plasma_hidden(void) { return false; }
void wd_plasma_settings(void) {}
void wd_plasma_set(bool pause,bool manual,int gain) { (void)pause; (void)manual; (void)gain; }
unsigned wd_plasma_prepare(int index,uint64_t position) { (void)index; (void)position; return 0; }
void wd_plasma_seek(unsigned id,uint64_t position) { (void)id; (void)position; }
void wd_plasma_clock(unsigned id,uint64_t position,uint64_t started)
{ (void)id; (void)position; (void)started; }
void wd_plasma_blend(unsigned from,unsigned to,unsigned weight)
{ (void)from; (void)to; (void)weight; }
bool wd_plasma_update(unsigned id,bool *ready,uint64_t *duration,uint64_t *deadline,uint64_t now)
{
    (void)id; (void)ready; (void)duration; (void)deadline; (void)now;
    return false;
}
void wd_plasma_activate(unsigned id) { (void)id; }
void wd_plasma_drop(unsigned id) { (void)id; }
#endif
