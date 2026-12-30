#include "gnome.h"
#include "session.h"
#include <stdlib.h>
#include <string.h>

static char token[37];
static unsigned visibility;

const char *wd_shell_token(void)
{
    return token[0] ? token : nullptr;
}

#ifdef WD_DBUS
#define SERVICE "io.github.kodkalcor.WallpaperDesk.Gnome"
#define OBJECT "/io/github/kodkalcor/WallpaperDesk/Gnome"
#define INTERFACE SERVICE "1"

static DBusConnection *bus;
static char owner[256];

static bool begin(const char *output)
{
    DBusMessage *call=wd_bus.dbus_message_new_method_call(SERVICE,OBJECT,INTERFACE,"Begin");
    if (!call) return false;
    DBusMessage *reply=nullptr;
    if (wd_bus.dbus_message_append_args(call,DBUS_TYPE_STRING,&output,DBUS_TYPE_INVALID))
        reply=wd_bus.dbus_connection_send_with_reply_and_block(bus,call,2000,nullptr);
    wd_bus.dbus_message_unref(call);
    if (!reply) return false;
    const char *id=nullptr,*sender=wd_bus.dbus_message_get_sender(reply);
    dbus_uint32_t state;
    bool ok=sender && sender[0]==':' && strlen(sender)<sizeof(owner)
        && wd_bus.dbus_message_get_args(reply,nullptr,DBUS_TYPE_STRING,&id,DBUS_TYPE_UINT32,&state,DBUS_TYPE_INVALID)
        && state<2 && strlen(id)==sizeof(token)-1 && strspn(id,"0123456789abcdef-")==sizeof(token)-1;
    if (ok) {
        memcpy(token,id,sizeof(token));
        memcpy(owner,sender,strlen(sender)+1);
        visibility=state;
    }
    wd_bus.dbus_message_unref(reply);
    return ok;
}
#endif

// Refuse to commit a buffer unless this exact toplevel has been classified.
// One confirmation per new monitor surface, never on a frame deadline.
bool wd_shell_confirm(const char *title)
{
#ifdef WD_DBUS
    if (!bus || !token[0]) return false;
    DBusMessage *call=wd_bus.dbus_message_new_method_call(owner,OBJECT,INTERFACE,"Confirm");
    if (!call) return false;
    DBusMessage *reply=nullptr;
    if (wd_bus.dbus_message_append_args(call,DBUS_TYPE_STRING,&title,DBUS_TYPE_INVALID))
        reply=wd_bus.dbus_connection_send_with_reply_and_block(bus,call,1500,nullptr);
    wd_bus.dbus_message_unref(call);
    if (!reply) return false;
    dbus_bool_t desktop;
    bool ok=wd_bus.dbus_message_has_sender(reply,owner)
        && wd_bus.dbus_message_get_args(reply,nullptr,DBUS_TYPE_BOOLEAN,&desktop,DBUS_TYPE_INVALID)
        && desktop;
    wd_bus.dbus_message_unref(reply);
    return ok && wd_shell_dispatch();
#else
    (void)title;
    return false;
#endif
}

// Probe once while the new surface has no buffer. Older extensions keep
// their normal opaque surface. Transition updates do not wait for replies.
bool wd_shell_opacity(const char *title,unsigned alpha,bool check)
{
#ifdef WD_DBUS
    if (!bus || !owner[0] || !title || !*title || alpha>255) return false;
    DBusMessage *call=wd_bus.dbus_message_new_method_call(owner,OBJECT,INTERFACE,"Opacity");
    if (!call) return false;
    dbus_uint32_t value=alpha;
    bool ok=wd_bus.dbus_message_append_args(call,DBUS_TYPE_STRING,&title,
                                            DBUS_TYPE_UINT32,&value,DBUS_TYPE_INVALID);
    if (ok && check) {
        DBusMessage *reply=wd_bus.dbus_connection_send_with_reply_and_block(bus,call,1000,nullptr);
        dbus_bool_t accepted=false;
        ok=reply && wd_bus.dbus_message_has_sender(reply,owner)
            && wd_bus.dbus_message_get_args(reply,nullptr,DBUS_TYPE_BOOLEAN,&accepted,DBUS_TYPE_INVALID)
            && accepted;
        if (reply) wd_bus.dbus_message_unref(reply);
    } else if (ok) {
        wd_bus.dbus_message_set_no_reply(call,true);
        ok=wd_bus.dbus_connection_send(bus,call,nullptr) && wd_bus.dbus_connection_read_write(bus,0);
    }
    wd_bus.dbus_message_unref(call);
    return ok;
#else
    (void)title; (void)alpha; (void)check;
    return false;
#endif
}

bool wd_shell_paused(bool auto_pause)
{
    return visibility==2 || (visibility==1 && auto_pause);
}

void wd_shell_close(void)
{
    token[0]=0;
    visibility=0;
#ifdef WD_DBUS
    if (bus) {
        wd_bus.dbus_connection_close(bus);
        wd_bus.dbus_connection_unref(bus);
        bus=nullptr;
    }
#endif
}

bool wd_shell_dispatch(void)
{
#ifdef WD_DBUS
    if (!bus || !wd_bus.dbus_connection_read_write(bus,0)) return false;
    DBusMessage *m;
    while ((m=wd_bus.dbus_connection_pop_message(bus))) {
        const char *name,*old,*current;
        bool lost=wd_bus.dbus_message_is_signal(m,DBUS_INTERFACE_DBUS,"NameOwnerChanged")
            && wd_bus.dbus_message_has_sender(m,DBUS_SERVICE_DBUS)
            && wd_bus.dbus_message_get_args(m,nullptr,DBUS_TYPE_STRING,&name,
                DBUS_TYPE_STRING,&old,DBUS_TYPE_STRING,&current,DBUS_TYPE_INVALID)
            && !strcmp(name,SERVICE) && *old;
        dbus_uint32_t state;
        if (owner[0] && wd_bus.dbus_message_has_sender(m,owner) && wd_bus.dbus_message_has_path(m,OBJECT)
            && wd_bus.dbus_message_is_signal(m,INTERFACE,"Visibility")
            && wd_bus.dbus_message_get_args(m,nullptr,DBUS_TYPE_UINT32,&state,DBUS_TYPE_INVALID) && state<=2)
            visibility=state;
        wd_bus.dbus_message_unref(m);
        if (lost) return false;
    }
    return true;
#else
    return false;
#endif
}

int wd_shell_open(const char *output)
{
#ifdef WD_DBUS
    const char *address=getenv("DBUS_SESSION_BUS_ADDRESS"),*display=getenv("WAYLAND_DISPLAY");
    if (!address || !*address || !display || !*display || !wd_bus_load()) return -1;
    bus=wd_bus.dbus_bus_get_private(DBUS_BUS_SESSION,nullptr);
    if (!bus) return -1;
    wd_bus.dbus_connection_set_exit_on_disconnect(bus,false);
    int fd=-1;
    if (wd_bus.dbus_connection_get_unix_fd(bus,&fd)) {
        DBusError error=DBUS_ERROR_INIT;
        wd_bus.dbus_bus_add_match(bus,"type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
            "member='NameOwnerChanged',arg0='" SERVICE "'",&error);
        bool subscribed=error.name==nullptr;
        wd_bus.dbus_error_free(&error);
        if (subscribed && begin(output) && wd_shell_dispatch()) return fd;
    }
    wd_shell_close();
#else
    (void)output;
#endif
    return -1;
}
