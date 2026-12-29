#include "appearance.h"
#include <stdlib.h>
#include <string.h>

#ifdef WD_DBUS
#include "session.h"

#ifndef WD_PORTAL_NAME
#define WD_PORTAL_NAME "org.freedesktop.portal.Desktop"
#endif
#define SETTINGS "org.freedesktop.portal.Settings"
#define OBJECT "/org/freedesktop/portal/desktop"
#define SECTION "org.freedesktop.appearance"
#define KEY "color-scheme"

static DBusConnection *bus;

static bool value(DBusMessageIter *it,bool *dark)
{
    // ReadOne and SettingChanged have one variant. Older Read has two.
    DBusMessageIter child[2];
    for (int i=0;i<2 && wd_bus.dbus_message_iter_get_arg_type(it)==DBUS_TYPE_VARIANT;i++) {
        wd_bus.dbus_message_iter_recurse(it,child+i);
        it=child+i;
    }
    if (wd_bus.dbus_message_iter_get_arg_type(it)!=DBUS_TYPE_UINT32) return false;
    dbus_uint32_t scheme;
    wd_bus.dbus_message_iter_get_basic(it,&scheme);
    *dark=scheme==1;
    return true;
}

static bool initial(bool *dark)
{
    const char *section=SECTION,*key=KEY;
    for (int i=0;i<2;i++) {
        DBusMessage *call=wd_bus.dbus_message_new_method_call(WD_PORTAL_NAME,OBJECT,SETTINGS,i ? "Read" : "ReadOne");
        if (!call) return false;
        DBusError error=DBUS_ERROR_INIT;
        DBusMessage *reply=nullptr;
        if (wd_bus.dbus_message_append_args(call,DBUS_TYPE_STRING,&section,DBUS_TYPE_STRING,&key,DBUS_TYPE_INVALID))
            reply=wd_bus.dbus_connection_send_with_reply_and_block(bus,call,150,&error);
        wd_bus.dbus_message_unref(call);
        bool legacy=wd_bus.dbus_error_has_name(&error,DBUS_ERROR_UNKNOWN_METHOD);
        wd_bus.dbus_error_free(&error);
        if (reply) {
            DBusMessageIter it;
            bool ok=wd_bus.dbus_message_iter_init(reply,&it) && value(&it,dark);
            wd_bus.dbus_message_unref(reply);
            return ok;
        }
        if (!legacy) break;
    }
    return false;
}

static bool string(DBusMessageIter *it,const char *expected)
{
    if (wd_bus.dbus_message_iter_get_arg_type(it)!=DBUS_TYPE_STRING) return false;
    const char *got;
    wd_bus.dbus_message_iter_get_basic(it,&got);
    return !strcmp(got,expected) && wd_bus.dbus_message_iter_next(it);
}
#endif

void wd_appearance_close(void)
{
#ifdef WD_DBUS
    if (bus) {
        wd_bus.dbus_connection_close(bus);
        wd_bus.dbus_connection_unref(bus);
        bus=nullptr;
    }
#endif
}

bool wd_appearance_read(bool *dark)
{
#ifdef WD_DBUS
    if (!bus || !wd_bus.dbus_connection_read_write(bus,0)) return false;
    DBusMessage *m;
    while ((m=wd_bus.dbus_connection_pop_message(bus))) {
        DBusMessageIter it;
        if (wd_bus.dbus_message_is_signal(m,SETTINGS,"SettingChanged") && wd_bus.dbus_message_has_path(m,OBJECT) &&
            wd_bus.dbus_message_iter_init(m,&it) && string(&it,SECTION) && string(&it,KEY)) {
            value(&it,dark);
        } else if (wd_bus.dbus_message_is_signal(m,DBUS_INTERFACE_DBUS,"NameOwnerChanged") &&
                   wd_bus.dbus_message_has_sender(m,DBUS_SERVICE_DBUS) && wd_bus.dbus_message_iter_init(m,&it) &&
                   string(&it,WD_PORTAL_NAME) && wd_bus.dbus_message_iter_next(&it) &&
                   wd_bus.dbus_message_iter_get_arg_type(&it)==DBUS_TYPE_STRING) {
            const char *owner;
            wd_bus.dbus_message_iter_get_basic(&it,&owner);
            if (*owner) initial(dark);
        }
        wd_bus.dbus_message_unref(m);
    }
    return true;
#else
    (void)dark;
    return false;
#endif
}

int wd_appearance_open(bool *dark)
{
    const char *theme=getenv("GTK_THEME");
    *dark=theme && (strstr(theme,":dark") || strstr(theme,"-dark"));
#ifdef WD_DBUS
    const char *address=getenv("DBUS_SESSION_BUS_ADDRESS");
    // Never start a private session bus on a headless or remote display.
    if (!address || !*address || !wd_bus_load()) return -1;
    bus=wd_bus.dbus_bus_get_private(DBUS_BUS_SESSION,nullptr);
    if (!bus) return -1;
    wd_bus.dbus_connection_set_exit_on_disconnect(bus,false);
    int fd=-1;
    if (wd_bus.dbus_connection_get_unix_fd(bus,&fd)) {
        wd_bus.dbus_bus_add_match(bus,"type='signal',sender='" WD_PORTAL_NAME "',path='" OBJECT
            "',interface='" SETTINGS "',member='SettingChanged',arg0='" SECTION "',arg1='" KEY "'",nullptr);
        wd_bus.dbus_bus_add_match(bus,"type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
            "member='NameOwnerChanged',arg0='" WD_PORTAL_NAME "'",nullptr);
        initial(dark);
        if (wd_appearance_read(dark)) return fd;
    }
    wd_appearance_close();
#endif
    return -1;
}
